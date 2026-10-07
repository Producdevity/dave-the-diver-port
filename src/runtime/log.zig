const std = @import("std");
const c = @cImport({
    @cUndef("_FORTIFY_SOURCE");
    @cDefine("_FORTIFY_SOURCE", "0");
    @cInclude("stdio.h");
    @cInclude("stdlib.h");
    @cInclude("errno.h");
});
const Diagnostic = @import("diagnostics").Scope;

comptime {
    if (@import("builtin").os.tag != .linux or @import("builtin").cpu.arch != .aarch64)
        @compileError("Android logging requires Linux AArch64");
}

pub export fn bionic___android_log_write(priority: c_int, tag: ?[*:0]const u8, message: [*:0]const u8) c_int {
    const saved_errno = std.c._errno().*;
    defer std.c._errno().* = saved_errno;
    // Match liblog's non-Android default: INFO and higher go to stderr.
    if (priority < 4) return -c.EPERM;
    write(priority, tag, message);
    return 1;
}

fn write(priority: c_int, tag: ?[*:0]const u8, message: [*:0]const u8) void {
    var diagnostic: Diagnostic = .{};
    diagnostic.begin();
    defer diagnostic.end();
    const level: [*:0]const u8 = switch (priority) {
        3 => "D",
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
}

var syslog_mutex: std.Thread.Mutex = .{};
var syslog_tag: ?[*:0]const u8 = null;
var syslog_options: c_int = 0;
var syslog_mask: c_int = 0xff;

var abort_mutex: std.Thread.Mutex = .{};
var abort_message = std.atomic.Value(?[*:0]const u8).init(null);

pub export fn bionic_android_set_abort_message(message: ?[*:0]const u8) void {
    const saved_errno = std.c._errno().*;
    defer std.c._errno().* = saved_errno;
    var diagnostic: Diagnostic = .{};
    diagnostic.begin();
    defer diagnostic.end();
    abort_mutex.lock();
    defer abort_mutex.unlock();
    if (abort_message.load(.acquire) != null) return;
    // The first diagnostic remains owned and readable until process exit.
    const copy = std.heap.page_allocator.dupeZ(u8, std.mem.span(message orelse "(null)")) catch return;
    abort_message.store(copy.ptr, .release);
}

pub fn abortMessage() ?[:0]const u8 {
    return std.mem.span(abort_message.load(.acquire) orelse return null);
}

pub export fn bionic_openlog(tag: ?[*:0]const u8, options: c_int, _: c_int) void {
    var diagnostic: Diagnostic = .{};
    diagnostic.begin();
    defer diagnostic.end();
    syslog_mutex.lock();
    defer syslog_mutex.unlock();
    syslog_tag = tag;
    syslog_options = options;
}

pub export fn bionic_closelog() void {
    bionic_openlog(null, 0, 0);
}

pub export fn bionic_setlogmask(mask: c_int) c_int {
    var diagnostic: Diagnostic = .{};
    diagnostic.begin();
    defer diagnostic.end();
    syslog_mutex.lock();
    defer syslog_mutex.unlock();
    const old = syslog_mask;
    if (mask != 0) syslog_mask = mask;
    return old;
}

pub export fn bionic_vsyslog(priority: c_int, format: [*:0]const u8, args: c.va_list) void {
    const saved_errno = std.c._errno().*;
    defer std.c._errno().* = saved_errno;
    var diagnostic: Diagnostic = .{};
    diagnostic.begin();
    defer diagnostic.end();
    syslog_mutex.lock();
    defer syslog_mutex.unlock();
    const severity: u3 = @truncate(@as(c_uint, @bitCast(priority)));
    if ((syslog_mask & (@as(c_int, 1) << severity)) == 0) return;
    const android_priority: c_int = switch (severity) {
        0...3 => 6,
        4 => 5,
        5...6 => 4,
        7 => 3,
    };
    var buffer: [1024]u8 = @splat(0);
    const count = c.vsnprintf(&buffer, buffer.len, format, args);
    if (count < 0) return;
    write(android_priority, syslog_tag, @ptrCast(&buffer));
    // Android emits a separate unprefixed stderr copy for LOG_PERROR.
    if ((syslog_options & 0x20) != 0) {
        const newline = count > 0 and count < buffer.len and buffer[@intCast(count - 1)] == '\n';
        _ = c.fprintf(c.stderr, "%s: %s%s", syslog_tag orelse "dave", @as([*:0]const u8, @ptrCast(&buffer)), @as([*:0]const u8, if (newline) "" else "\n"));
        _ = c.fflush(c.stderr);
    }
}

pub extern fn bionic_syslog(priority: c_int, format: [*:0]const u8, ...) void;

pub export fn bionic___android_log_vprint(priority: c_int, tag: ?[*:0]const u8, format: [*:0]const u8, args: c.va_list) c_int {
    const saved_errno = std.c._errno().*;
    defer std.c._errno().* = saved_errno;
    if (priority < 4) return -c.EPERM;
    var diagnostic: Diagnostic = .{};
    diagnostic.begin();
    defer diagnostic.end();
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
    if (std.mem.eql(u8, name, "android_set_abort_message")) return @intFromPtr(&bionic_android_set_abort_message);
    inline for (.{ "openlog", "closelog", "setlogmask", "syslog", "vsyslog" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(@This(), "bionic_" ++ symbol));
    }
    if (std.mem.eql(u8, name, "__android_log_write")) return @intFromPtr(&bionic___android_log_write);
    if (std.mem.eql(u8, name, "__android_log_print")) return @intFromPtr(&bionic___android_log_print);
    if (std.mem.eql(u8, name, "__android_log_vprint")) return @intFromPtr(&bionic___android_log_vprint);
    if (std.mem.eql(u8, name, "__assert2")) return @intFromPtr(&bionic___assert2);
    return null;
}
