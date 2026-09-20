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

test "syslog masks priorities, resets options and preserves formatted diagnostics" {
    const capture = try Capture.start();
    defer capture.stop();
    defer log.bionic_closelog();
    defer _ = log.bionic_setlogmask(0xff);
    try std.testing.expectEqual(0xff, log.bionic_setlogmask(1 << 3));
    try std.testing.expectEqual(1 << 3, log.bionic_setlogmask(0));
    log.bionic_openlog("IL2CPP", 0x20, 8);
    std.c._errno().* = c.E2BIG;
    log.bionic_syslog(6, "hidden");
    log.bionic_syslog(8 | 3, "%s %lld %.2f", @as([*:0]const u8, "error"), @as(c_longlong, 0x123456789), @as(f64, 2.5));
    try std.testing.expectEqual(c.E2BIG, std.c._errno().*);
    log.bionic_closelog();
    try std.testing.expectEqual(1 << 3, log.bionic_setlogmask(0xff));
    log.bionic_syslog(7, "debug");
    log.bionic_syslog(4, "warning");
    log.bionic_syslog(5, "notice");
    var buffer: [1024]u8 = undefined;
    try std.testing.expectEqualStrings("[E] IL2CPP: error 4886718345 2.50\nIL2CPP: error 4886718345 2.50\n[D] dave: debug\n[W] dave: warning\n[I] dave: notice\n", capture.read(&buffer));
}

test "syslog bounds messages and avoids an extra PERROR newline" {
    const capture = try Capture.start();
    defer capture.stop();
    log.bionic_openlog("test", 0x20, 0);
    defer log.bionic_closelog();
    log.bionic_syslog(6, "line\n");
    const message: [1500:0]u8 = @splat('x');
    log.bionic_syslog(6, "%s", @as([*:0]const u8, &message));
    var buffer: [4096]u8 = undefined;
    const output = capture.read(&buffer);
    const prefix = "[I] test: line\n\ntest: line\n[I] test: ";
    try std.testing.expect(std.mem.startsWith(u8, output, prefix));
    try std.testing.expectEqual(prefix.len + 1023 + 1 + 6 + 1023 + 1, output.len);
    try std.testing.expect(std.mem.allEqual(u8, output[prefix.len .. prefix.len + 1023], 'x'));
    try std.testing.expectEqualStrings("\ntest: ", output[prefix.len + 1023 .. prefix.len + 1030]);
    try std.testing.expect(std.mem.allEqual(u8, output[prefix.len + 1030 .. output.len - 1], 'x'));
}

test "abort metadata copies the first message without terminating or logging" {
    const capture = try Capture.start();
    defer capture.stop();
    for ([_]bool{ false, true }) |null_message| {
        const child = c.fork();
        if (child == 0) {
            if (log.abortMessage() != null) c._exit(1);
            var message: [4096:0]u8 = @splat('x');
            std.c._errno().* = c.E2BIG;
            log.bionic_android_set_abort_message(if (null_message) null else &message);
            if (std.c._errno().* != c.E2BIG) c._exit(2);
            @memset(&message, 'y');
            log.bionic_android_set_abort_message("later failure");
            const retained = log.abortMessage() orelse c._exit(3);
            if (null_message) {
                if (!std.mem.eql(u8, retained, "(null)")) c._exit(4);
            } else {
                if (retained.len != 4096 or !std.mem.allEqual(u8, retained, 'x')) c._exit(5);
            }
            c._exit(0);
        }
        try std.testing.expect(child > 0);
        var status: c_int = 0;
        try std.testing.expectEqual(child, c.waitpid(child, &status, 0));
        try std.testing.expectEqual(0, status);
    }
    var output: [32]u8 = undefined;
    try std.testing.expectEqual(0, capture.read(&output).len);
    try std.testing.expect(log.abortMessage() == null);
}

fn publishAbort(message: [*:0]const u8) void {
    log.bionic_android_set_abort_message(message);
}

test "concurrent abort messages publish one complete diagnostic" {
    const child = c.fork();
    if (child == 0) {
        var workers: [8]std.Thread = undefined;
        for (&workers, 0..) |*worker, index| {
            worker.* = std.Thread.spawn(.{}, publishAbort, .{if (index % 2 == 0) @as([*:0]const u8, "first contender") else @as([*:0]const u8, "second contender")}) catch c._exit(1);
        }
        for (workers) |worker| worker.join();
        const retained = log.abortMessage() orelse c._exit(2);
        if (!std.mem.eql(u8, retained, "first contender") and !std.mem.eql(u8, retained, "second contender")) c._exit(3);
        const pointer = retained.ptr;
        log.bionic_android_set_abort_message("replacement");
        if (log.abortMessage().?.ptr != pointer) c._exit(4);
        c._exit(0);
    }
    try std.testing.expect(child > 0);
    var status: c_int = 0;
    try std.testing.expectEqual(child, c.waitpid(child, &status, 0));
    try std.testing.expectEqual(0, status);
}
