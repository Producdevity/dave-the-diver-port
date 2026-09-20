const std = @import("std");
const log = @import("log");
const c = @cImport({
    @cInclude("stdio.h");
    @cInclude("unistd.h");
    @cInclude("errno.h");
    @cInclude("signal.h");
    @cInclude("sys/wait.h");
});

const Capture = struct {
    file: *c.FILE,
    saved: c_int,
    fn start() !Capture {
        const file = c.tmpfile() orelse return error.TempFileFailed;
        errdefer _ = c.fclose(file);
        _ = c.fflush(c.stderr);
        const saved = c.dup(2);
        if (saved < 0) return error.DupFailed;
        errdefer _ = c.close(saved);
        if (c.dup2(c.fileno(file), 2) < 0) return error.RedirectFailed;
        return .{ .file = file, .saved = saved };
    }
    fn stop(self: Capture) void {
        _ = c.fflush(c.stderr);
        _ = c.dup2(self.saved, 2);
        _ = c.close(self.saved);
        _ = c.fclose(self.file);
    }
    fn read(self: Capture, buffer: []u8) []u8 {
        _ = c.fflush(c.stderr);
        c.rewind(self.file);
        return buffer[0..c.fread(buffer.ptr, 1, buffer.len, self.file)];
    }
};

test "logging preserves errno and formats integer and floating varargs" {
    const capture = try Capture.start();
    defer capture.stop();
    std.c._errno().* = c.E2BIG;
    try std.testing.expectEqual(-c.EPERM, log.bionic___android_log_write(3, "hidden", "debug"));
    try std.testing.expectEqual(c.E2BIG, std.c._errno().*);
    try std.testing.expectEqual(1, log.bionic___android_log_print(4, "Unity", "%s %lld %.2f", @as([*:0]const u8, "value"), @as(c_longlong, 0x123456789), @as(f64, 2.5)));
    try std.testing.expectEqual(c.E2BIG, std.c._errno().*);
    try std.testing.expectEqual(1, log.bionic___android_log_write(7, null, "fatal priority does not abort"));
    var buffer: [512]u8 = undefined;
    try std.testing.expectEqualStrings("[I] Unity: value 4886718345 2.50\n[F] dave: fatal priority does not abort\n", capture.read(&buffer));
}

test "formatted messages use Android's bounded buffer" {
    const capture = try Capture.start();
    defer capture.stop();
    const message: [1500:0]u8 = @splat('x');
    try std.testing.expectEqual(1, log.bionic___android_log_print(5, "test", "%s", @as([*:0]const u8, &message)));
    var buffer: [2048]u8 = undefined;
    const output = capture.read(&buffer);
    try std.testing.expectEqual(10 + 1023 + 1, output.len);
    try std.testing.expect(std.mem.startsWith(u8, output, "[W] test: "));
    try std.testing.expect(std.mem.allEqual(u8, output[10 .. output.len - 1], 'x'));
    try std.testing.expectEqual('\n', output[output.len - 1]);
}

test "Android assertion emits its details and terminates with SIGABRT" {
    const capture = try Capture.start();
    defer capture.stop();
    const child = c.fork();
    if (child == 0) log.bionic___assert2("engine.cpp", 42, "startup", "handle != nullptr");
    try std.testing.expect(child > 0);
    var status: c_int = 0;
    try std.testing.expectEqual(child, c.waitpid(child, &status, 0));
    try std.testing.expectEqual(c.SIGABRT, status & 0x7f);
    var buffer: [512]u8 = undefined;
    try std.testing.expectEqualStrings("[F] libc: engine.cpp:42: startup: assertion \"handle != nullptr\" failed\n", capture.read(&buffer));
}
