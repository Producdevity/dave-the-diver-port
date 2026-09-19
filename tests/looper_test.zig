const std = @import("std");
const looper = @import("looper");
const expect = std.testing.expect;
const equal = std.testing.expectEqual;

const Run = struct {
    function: *const fn () anyerror!void,
    result: anyerror!void = {},

    fn execute(self: *Run) void {
        self.result = self.function();
    }
};

fn onThread(function: *const fn () anyerror!void) !void {
    var run = Run{ .function = function };
    const thread = try std.Thread.spawn(.{}, Run.execute, .{&run});
    thread.join();
    try run.result;
}

fn consume(fd: c_int, events: c_int, data: ?*anyopaque) callconv(.c) c_int {
    const count: *usize = @ptrCast(@alignCast(data.?));
    if (events & looper.input != 0) {
        var byte: [1]u8 = undefined;
        _ = std.posix.read(fd, &byte) catch return 0;
        count.* += 1;
    }
    return 0;
}

fn callbacksAndIdentifiers() !void {
    try expect(looper.ALooper_forThread() == null);
    const loop = looper.ALooper_prepare(1) orelse return error.PrepareFailed;
    try expect(looper.ALooper_prepare(0) == loop);
    const first = try std.posix.pipe();
    defer for (first) |fd| std.posix.close(fd);
    const second = try std.posix.pipe();
    defer for (second) |fd| std.posix.close(fd);
    var called: usize = 0;
    try equal(1, looper.ALooper_addFd(loop, first[0], -2, looper.input, consume, &called));
    try equal(1, looper.ALooper_addFd(loop, second[0], 17, looper.input, null, &called));
    _ = try std.posix.write(first[1], "a");
    _ = try std.posix.write(second[1], "b");
    var fd: c_int = 9;
    var events: c_int = 9;
    var data: ?*anyopaque = &called;
    try equal(looper.callback, looper.ALooper_pollOnce(100, &fd, &events, &data));
    try equal(1, called);
    try equal(0, fd);
    try equal(0, events);
    try expect(data == null);
    try equal(17, looper.ALooper_pollOnce(0, &fd, &events, &data));
    try equal(second[0], fd);
    try equal(looper.input, events);
    try expect(data == @as(?*anyopaque, &called));
    try equal(0, looper.ALooper_removeFd(loop, first[0]));
    try equal(1, looper.ALooper_removeFd(loop, second[0]));
    try equal(looper.timeout, looper.ALooper_pollOnce(0, null, null, null));
}

test "callbacks run before pending identifier events and can unregister themselves" {
    try onThread(callbacksAndIdentifiers);
}

const Replace = struct { loop: *looper.Looper, calls: usize = 0 };

fn replace(fd: c_int, _: c_int, data: ?*anyopaque) callconv(.c) c_int {
    const state: *Replace = @ptrCast(@alignCast(data.?));
    state.calls += 1;
    _ = looper.ALooper_addFd(state.loop, fd, 23, looper.input, null, null);
    return 0;
}

fn replaceRegistration() !void {
    const loop = looper.ALooper_prepare(1) orelse return error.PrepareFailed;
    const pipe = try std.posix.pipe();
    defer for (pipe) |fd| std.posix.close(fd);
    var state = Replace{ .loop = loop };
    try equal(1, looper.ALooper_addFd(loop, pipe[0], -2, looper.input, replace, &state));
    _ = try std.posix.write(pipe[1], "a");
    try equal(looper.callback, looper.ALooper_pollOnce(100, null, null, null));
    try equal(1, state.calls);
    try equal(23, looper.ALooper_pollOnce(100, null, null, null));
    try equal(1, looper.ALooper_removeFd(loop, pipe[0]));
}

test "returning zero does not remove a replacement installed inside the callback" {
    try onThread(replaceRegistration);
}

fn wakeThread(loop: *looper.Looper) void {
    std.Thread.sleep(10 * std.time.ns_per_ms);
    looper.ALooper_wake(loop);
    looper.ALooper_release(loop);
}

fn crossThreadWake() !void {
    const loop = looper.ALooper_prepare(0) orelse return error.PrepareFailed;
    const pipe = try std.posix.pipe();
    defer for (pipe) |fd| std.posix.close(fd);
    try equal(-1, looper.ALooper_addFd(loop, pipe[0], 1, looper.input, null, null));
    looper.ALooper_acquire(loop);
    const thread = try std.Thread.spawn(.{}, wakeThread, .{loop});
    defer thread.join();
    try equal(looper.wake, looper.ALooper_pollOnce(1000, null, null, null));
    try equal(looper.timeout, looper.ALooper_pollOnce(0, null, null, null));
}

test "another thread can wake a blocked poll and release its reference" {
    try onThread(crossThreadWake);
}

fn hangupAndPollAll() !void {
    const loop = looper.ALooper_prepare(1) orelse return error.PrepareFailed;
    const pipe = try std.posix.pipe();
    defer std.posix.close(pipe[0]);
    try equal(1, looper.ALooper_addFd(loop, pipe[0], 4, looper.input, null, null));
    std.posix.close(pipe[1]);
    var events: c_int = 0;
    try equal(4, looper.ALooper_pollOnce(100, null, &events, null));
    try expect(events & looper.hangup != 0);
    try equal(1, looper.ALooper_removeFd(loop, pipe[0]));
    const other = try std.posix.pipe();
    defer for (other) |fd| std.posix.close(fd);
    var called: usize = 0;
    try equal(1, looper.ALooper_addFd(loop, other[0], -2, looper.input, consume, &called));
    _ = try std.posix.write(other[1], "a");
    try equal(looper.timeout, looper.ALooper_pollAll(0, null, null, null));
    try equal(1, called);
}

test "hangups are reported and pollAll consumes callbacks before returning" {
    try onThread(hangupAndPollAll);
}

test "poll without a thread looper reports an error" {
    try equal(looper.failure, looper.ALooper_pollOnce(0, null, null, null));
}

fn prepareOnly() !void {
    _ = looper.ALooper_prepare(1) orelse return error.PrepareFailed;
}

fn descriptorCount() !usize {
    var directory = try std.fs.openDirAbsolute("/proc/self/fd", .{ .iterate = true });
    defer directory.close();
    var iterator = directory.iterate();
    var count: usize = 0;
    while (try iterator.next()) |_| count += 1;
    return count;
}

test "thread exit releases the looper and its descriptors" {
    const before = try descriptorCount();
    for (0..16) |_| try onThread(prepareOnly);
    try equal(before, try descriptorCount());
}
