const std = @import("std");
const libc = @import("libc");
const c = @cImport({
    @cInclude("errno.h");
    @cInclude("unistd.h");
    @cInclude("sys/wait.h");
});
const equal = std.testing.expectEqual;

fn function(comptime T: type, name: []const u8) T {
    return @ptrFromInt(libc.lookup(name) orelse @panic("missing libc import"));
}

test "rand48 matches Android seed truncation and 31-bit sequences" {
    const seed = function(*const fn (c_long) callconv(.c) void, "srand48");
    const next = function(*const fn () callconv(.c) c_long, "lrand48");
    for ([_]c_long{ 0, 1, -1, 0x12345678, 0x1234567812345678, std.math.minInt(c_long) }) |value| {
        var state: u48 = (@as(u48, @truncate(@as(u64, @bitCast(value)))) << 16) | 0x330e;
        seed(value);
        for (0..1024) |_| {
            state = state *% 0x5deece66d +% 11;
            try equal(@as(c_long, state >> 17), next());
        }
    }
    seed(0);
    const first = next();
    _ = next();
    seed(0);
    try equal(first, next());
}

test "memory imports preserve alignment, zeroing and overlapping data" {
    const allocate = function(*const fn (usize, usize) callconv(.c) ?[*]u8, "calloc");
    const release = function(*const fn (?*anyopaque) callconv(.c) void, "free");
    const resize = function(*const fn (?*anyopaque, usize) callconv(.c) ?[*]u8, "realloc");
    const move = function(*const fn ([*]u8, [*]const u8, usize) callconv(.c) *anyopaque, "memmove");
    const initial = allocate(32, 1) orelse return error.OutOfMemory;
    for (initial[0..32]) |byte| try equal(0, byte);
    @memcpy(initial[0..8], "abcdefgh");
    _ = move(initial + 2, initial, 6);
    try std.testing.expectEqualStrings("ababcdef", initial[0..8]);
    const grown = resize(initial, 1024) orelse {
        release(initial);
        return error.OutOfMemory;
    };
    defer release(grown);
    try std.testing.expectEqualStrings("ababcdef", grown[0..8]);
    const aligned = function(*const fn (*?*anyopaque, usize, usize) callconv(.c) c_int, "posix_memalign");
    var pointer: ?*anyopaque = null;
    try equal(0, aligned(&pointer, 256, 1024));
    defer release(pointer);
    try equal(0, @intFromPtr(pointer.?) % 256);
}

test "string truncation and parsing retain C contracts and errno" {
    var bytes: [8]u8 = @splat(0xaa);
    try equal(6, libc.bionic_strlcpy(&bytes, "abcdef", 4));
    try std.testing.expectEqualSlices(u8, &.{ 'a', 'b', 'c', 0, 0xaa }, bytes[0..5]);
    try equal(6, libc.bionic_strlcpy(&bytes, "abcdef", 0));
    try equal('a', bytes[0]);
    const parse = function(*const fn ([*:0]const u8, *?[*:0]u8, c_int) callconv(.c) c_long, "strtol");
    var end: ?[*:0]u8 = null;
    try equal(42, parse("42tail", &end, 10));
    try std.testing.expectEqualStrings("tail", std.mem.span(end.?));
    libc.bionic___errno().* = 0;
    try equal(std.math.maxInt(c_long), parse("999999999999999999999999999999999", &end, 10));
    try equal(c.ERANGE, libc.bionic___errno().*);
    var message: [128]u8 = undefined;
    try equal(0, libc.bionic_strerror_r(c.ENOENT, &message, message.len));
    try std.testing.expect(std.mem.sliceTo(&message, 0).len != 0);
    try equal(c.ERANGE, libc.bionic_strerror_r(c.ENOENT, &message, 1));
    try std.testing.expect(std.mem.span(libc.bionic___gnu_strerror_r(c.ENOENT, &message, message.len)).len != 0);
}

test "scalar math and variadic formatting use the AArch64 C ABI" {
    const pow = function(*const fn (f64, f64) callconv(.c) f64, "pow");
    const sincos = function(*const fn (f64, *f64, *f64) callconv(.c) void, "sincos");
    const modf = function(*const fn (f32, *f32) callconv(.c) f32, "modff");
    const divide = function(*const fn (c_int, c_int) callconv(.c) extern struct { quotient: c_int, remainder: c_int }, "div");
    try equal(1024.0, pow(2, 10));
    var sine: f64 = undefined;
    var cosine: f64 = undefined;
    sincos(0, &sine, &cosine);
    try equal(0.0, sine);
    try equal(1.0, cosine);
    var integer: f32 = undefined;
    try equal(@as(f32, 0.25), modf(3.25, &integer));
    try equal(@as(f32, 3), integer);
    const division = divide(-17, 5);
    try equal(-3, division.quotient);
    try equal(-2, division.remainder);
    const format = function(*const fn ([*]u8, usize, [*:0]const u8, ...) callconv(.c) c_int, "snprintf");
    var output: [32]u8 = undefined;
    try equal(9, format(&output, output.len, "%d %.2f %s", @as(c_int, 7), @as(f64, 2.5), @as([*:0]const u8, "ok")));
    try std.testing.expectEqualStrings("7 2.50 ok", std.mem.sliceTo(&output, 0));
}

fn destructor(argument: ?*anyopaque) callconv(.c) void {
    const counter: *usize = @ptrCast(@alignCast(argument.?));
    counter.* += 1;
}
var fork_counter: usize = 0;
fn prepare() callconv(.c) void {
    fork_counter += 1;
}
fn parent() callconv(.c) void {
    fork_counter += 10;
}
fn child() callconv(.c) void {
    fork_counter += 100;
}

test "guest DSO finalization runs destructors once and unregisters fork callbacks" {
    const register = function(*const fn (*const fn (?*anyopaque) callconv(.c) void, ?*anyopaque, ?*anyopaque) callconv(.c) c_int, "__cxa_atexit");
    const finalize = function(*const fn (?*anyopaque) callconv(.c) void, "__cxa_finalize");
    const atfork = function(*const fn (?*const fn () callconv(.c) void, ?*const fn () callconv(.c) void, ?*const fn () callconv(.c) void, ?*anyopaque) callconv(.c) c_int, "__register_atfork");
    var dso: u8 = 0;
    var count: usize = 0;
    defer finalize(&dso);
    try equal(0, register(destructor, &count, &dso));
    try equal(0, atfork(prepare, parent, child, &dso));
    fork_counter = 0;
    const pid = c.fork();
    if (pid == 0) c._exit(if (fork_counter == 101) 0 else 1);
    try std.testing.expect(pid > 0);
    var status: c_int = 0;
    try equal(pid, c.waitpid(pid, &status, 0));
    try equal(0, status);
    try equal(11, fork_counter);
    finalize(&dso);
    finalize(&dso);
    try equal(1, count);
    const second = c.fork();
    if (second == 0) c._exit(if (fork_counter == 11) 0 else 1);
    try std.testing.expect(second > 0);
    try equal(second, c.waitpid(second, &status, 0));
    try equal(0, status);
    try equal(11, fork_counter);
}

test "ABI-sensitive object APIs do not fall through to host libc" {
    inline for (.{ "fopen", "__sF", "stat", "pthread_create", "setjmp", "newlocale", "opendir", "syscall" }) |name| {
        try equal(null, libc.lookup(name));
    }
}
