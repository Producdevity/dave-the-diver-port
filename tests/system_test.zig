const std = @import("std");
const system = @import("system");
const c = @cImport({
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("unistd.h");
    @cInclude("sys/auxv.h");
    @cInclude("sys/resource.h");
    @cInclude("stdlib.h");
    @cInclude("string.h");
    @cInclude("errno.h");
});
const equal = std.testing.expectEqual;
fn function(comptime T: type, name: []const u8) T {
    return @ptrFromInt(system.lookup(name) orelse @panic("missing system import"));
}

test "Android configuration IDs query actual host page size and processors" {
    try equal(c.sysconf(c._SC_PAGESIZE), system.bionic_sysconf(0x27));
    try equal(c.sysconf(c._SC_PAGESIZE), system.bionic_sysconf(0x28));
    try equal(c.sysconf(c._SC_NPROCESSORS_ONLN), system.bionic_sysconf(0x61));
    try equal(-1, system.bionic_sysconf(-1));
    try equal(c.EINVAL, std.c._errno().*);
    const auxiliary = function(*const fn (c_ulong) callconv(.c) c_ulong, "getauxval");
    try equal(@as(c_ulong, @intCast(system.bionic_sysconf(0x28))), auxiliary(c.AT_PAGESZ));
    try equal(c.getauxval(c.AT_HWCAP), auxiliary(c.AT_HWCAP));
}

test "environment pointer follows setenv reallocations and unsetenv" {
    const name = "DAVE_SYSTEM_ABI_TEST";
    const set = function(*const fn ([*:0]const u8, [*:0]const u8, c_int) callconv(.c) c_int, "setenv");
    const unset = function(*const fn ([*:0]const u8) callconv(.c) c_int, "unsetenv");
    const get = function(*const fn ([*:0]const u8) callconv(.c) ?[*:0]u8, "getenv");
    const previous = c.getenv(name);
    const saved = if (previous != null) c.strdup(previous) else null;
    if (previous != null and saved == null) return error.OutOfMemory;
    defer {
        if (saved != null) {
            _ = set(name, @ptrCast(saved), 1);
            c.free(saved);
        } else _ = unset(name);
    }
    try equal(0, unset(name));
    try equal(null, get(name));
    const environment: *[*:null]?[*:0]u8 = @ptrFromInt(system.lookup("environ").?);
    try equal(0, set(name, "first", 1));
    try equal(0, set(name, "ignored", 0));
    try std.testing.expectEqualStrings("first", std.mem.span(get(name).?));
    try equal(0, set(name, "second", 1));
    var found = false;
    for (std.mem.span(environment.*)) |entry| {
        if (std.mem.eql(u8, std.mem.span(entry.?), name ++ "=second")) found = true;
    }
    try std.testing.expect(found);
    try equal(0, unset(name));
    try equal(null, get(name));
    try equal(-1, set("invalid=name", "value", 1));
    try equal(c.EINVAL, std.c._errno().*);
}

test "kernel identity layout and thread IDs retain host semantics" {
    var guarded: extern struct { value: system.Utsname, guard: [16]u8 } = undefined;
    guarded.guard = @splat(0xa5);
    try equal(0, function(*const fn (*system.Utsname) callconv(.c) c_int, "uname")(&guarded.value));
    try std.testing.expectEqualStrings("Linux", std.mem.sliceTo(&guarded.value.sysname, 0));
    try std.testing.expectEqualStrings("aarch64", std.mem.sliceTo(&guarded.value.machine, 0));
    for (guarded.guard) |byte| try equal(0xa5, byte);
    try equal(c.getpid(), function(*const fn () callconv(.c) c_int, "getpid")());
    const Worker = struct {
        fn run(tid: *c_int) void {
            tid.* = system.bionic_gettid();
        }
    };
    var tid: c_int = 0;
    const thread = try std.Thread.spawn(.{}, Worker.run, .{&tid});
    thread.join();
    try std.testing.expect(tid > 0 and tid != system.bionic_gettid());
    try equal(c.getuid(), function(*const fn () callconv(.c) c_uint, "getuid")());
    try equal(c.geteuid(), function(*const fn () callconv(.c) c_uint, "geteuid")());
    try equal(c.getegid(), function(*const fn () callconv(.c) c_uint, "getegid")());
    try equal(c.getpriority(c.PRIO_PROCESS, 0), function(*const fn (c_int, c_uint) callconv(.c) c_int, "getpriority")(0, 0));
    try equal(0, function(*const fn () callconv(.c) c_int, "sched_yield")());
}
