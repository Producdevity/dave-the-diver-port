const std = @import("std");
const c = @cImport({
    @cUndef("_FORTIFY_SOURCE");
    @cDefine("_FORTIFY_SOURCE", "0");
    @cInclude("stdio.h");
    @cInclude("stdlib.h");
    @cInclude("errno.h");
});

comptime {
    if (@import("builtin").os.tag != .linux or @import("builtin").cpu.arch != .aarch64)
        @compileError("Android logging requires Linux AArch64");
}

pub export fn bionic___android_log_write(priority: c_int, tag: ?[*:0]const u8, message: [*:0]const u8) c_int {
    const saved_errno = std.c._errno().*;
    defer std.c._errno().* = saved_errno;
    // Match liblog's non-Android default: INFO and higher go to stderr.
    if (priority < 4) return -c.EPERM;
    const level: [*:0]const u8 = switch (priority) {
        4 => "I",
        5 => "W",
        6 => "E",
        7 => "F",
        8 => "S",
        else => "?",
    };
    c.flockfile(c.stderr);
    defer c.funlockfile(c.stderr);
    _ = c.fprintf(c.stderr, "[%s] %s: %s\n", level, tag orelse "dave", message);
    _ = c.fflush(c.stderr);
    return 1;
}

pub export fn bionic___android_log_vprint(priority: c_int, tag: ?[*:0]const u8, format: [*:0]const u8, args: c.va_list) c_int {
    const saved_errno = std.c._errno().*;
    defer std.c._errno().* = saved_errno;
    if (priority < 4) return -c.EPERM;
    var buffer: [1024]u8 = @splat(0);
    _ = c.vsnprintf(&buffer, buffer.len, format, args);
    return bionic___android_log_write(priority, tag, @ptrCast(&buffer));
}

pub extern fn bionic___android_log_print(priority: c_int, tag: ?[*:0]const u8, format: [*:0]const u8, ...) c_int;

pub export fn bionic___assert2(file: [*:0]const u8, line: c_int, function: [*:0]const u8, expression: [*:0]const u8) noreturn {
    _ = bionic___android_log_print(7, "libc", "%s:%d: %s: assertion \"%s\" failed", file, line, function, expression);
    c.abort();
}

pub fn lookup(name: []const u8) ?usize {
    if (std.mem.eql(u8, name, "__android_log_write")) return @intFromPtr(&bionic___android_log_write);
    if (std.mem.eql(u8, name, "__android_log_print")) return @intFromPtr(&bionic___android_log_print);
    if (std.mem.eql(u8, name, "__android_log_vprint")) return @intFromPtr(&bionic___android_log_vprint);
    if (std.mem.eql(u8, name, "__assert2")) return @intFromPtr(&bionic___assert2);
    return null;
}
