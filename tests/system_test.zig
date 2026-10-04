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
    @cInclude("fcntl.h");
    @cInclude("sys/mman.h");
});
const equal = std.testing.expectEqual;
fn function(comptime T: type, name: []const u8) T {
    return @ptrFromInt(system.lookup(name) orelse @panic("missing system import"));
}

test "Android properties describe the guest ABI without inventing firmware values" {
    const get = function(*const fn ([*:0]const u8, [*]u8) callconv(.c) c_int, "__system_property_get");
    for ([_][*:0]const u8{ "ro.product.cpu.abi", "ro.product.cpu.abilist", "ro.product.cpu.abilist64", "ro.product.cpu.abi2", "ro.arch", "ro.product.device", "ro.build.version.sdk", "unknown", "" }) |key| {
        var buffer: [94]u8 = @splat(0xaa);
        std.c._errno().* = c.E2BIG;
        const length = get(key, buffer[1..].ptr);
        try equal(c.E2BIG, std.c._errno().*);
        const expected: []const u8 = if (std.mem.startsWith(u8, std.mem.span(key), "ro.product.cpu.abi") and !std.mem.eql(u8, std.mem.span(key), "ro.product.cpu.abi2")) "arm64-v8a" else "";
        try equal(@as(c_int, @intCast(expected.len)), length);
        try std.testing.expectEqualStrings(expected, std.mem.sliceTo(buffer[1..], 0));
        try equal(0xaa, buffer[0]);
        try std.testing.expect(std.mem.allEqual(u8, buffer[expected.len + 2 ..], 0xaa));
    }
}

test "cached Android properties preserve lookup, read and callback semantics" {
    const find = function(*const fn ([*:0]const u8) callconv(.c) ?*const system.Property, "__system_property_find");
    const read = function(*const fn (*const system.Property, ?[*]u8, [*]u8) callconv(.c) c_int, "__system_property_read");
    const serial = function(*const fn (*const system.Property) callconv(.c) u32, "__system_property_serial");
    const Callback = *const fn (?*anyopaque, [*:0]const u8, [*:0]const u8, u32) callconv(.c) void;
    const invoke = function(*const fn (*const system.Property, Callback, ?*anyopaque) callconv(.c) void, "__system_property_read_callback");
    const Result = struct {
        var null_calls: usize = 0;
        name: [32]u8 = @splat(0xaa),
        value: [92]u8 = @splat(0xaa),
        serial: u32 = 0,
        tid: c_int = 0,
        calls: usize = 0,
        fn receive(cookie: ?*anyopaque, name: [*:0]const u8, value: [*:0]const u8, number: u32) callconv(.c) void {
            if (cookie) |pointer| {
                const self: *@This() = @ptrCast(@alignCast(pointer));
                const key = std.mem.span(name);
                const text = std.mem.span(value);
                @memcpy(self.name[0 .. key.len + 1], name[0 .. key.len + 1]);
                @memcpy(self.value[0 .. text.len + 1], value[0 .. text.len + 1]);
                self.serial = number;
                self.tid = system.bionic_gettid();
                self.calls += 1;
            } else null_calls += 1;
        }
    };
    for ([_][*:0]const u8{ "", "unknown", "ro.build.fingerprint", "ro.build.version.sdk", "ro.product.cpu.abi2" }) |key| {
        std.c._errno().* = c.E2BIG;
        try equal(null, find(key));
        try equal(c.E2BIG, std.c._errno().*);
    }
    for ([_][*:0]const u8{ "ro.product.cpu.abi", "ro.product.cpu.abilist", "ro.product.cpu.abilist64" }) |key| {
        const property = find(key).?;
        try equal(property, find(key).?);
        var name: [34]u8 = @splat(0xaa);
        var value: [94]u8 = @splat(0xaa);
        try equal(9, read(property, name[1..].ptr, value[1..].ptr));
        try std.testing.expectEqualStrings(std.mem.span(key), std.mem.sliceTo(name[1..], 0));
        try std.testing.expectEqualStrings("arm64-v8a", std.mem.sliceTo(value[1..], 0));
        try equal(0xaa, name[0]);
        try equal(0xaa, value[0]);
        try std.testing.expect(std.mem.allEqual(u8, name[std.mem.len(key) + 2 ..], 0xaa));
        try std.testing.expect(std.mem.allEqual(u8, value[11..], 0xaa));
        try equal(9, read(property, null, value[1..].ptr));
        var result: Result = .{};
        invoke(property, Result.receive, &result);
        try equal(1, result.calls);
        try equal(system.bionic_gettid(), result.tid);
        try std.testing.expectEqualStrings(std.mem.span(key), std.mem.sliceTo(&result.name, 0));
        try std.testing.expectEqualStrings("arm64-v8a", std.mem.sliceTo(&result.value, 0));
        try equal(serial(property), result.serial);
        try equal(@as(u32, 9) << 24, serial(property));
        Result.null_calls = 0;
        invoke(property, Result.receive, null);
        try equal(1, Result.null_calls);
    }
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

test "raw syscall and ioctl preserve kernel returns and descriptor flags" {
    const syscall = function(*const fn (c_long, ...) callconv(.c) c_long, "syscall");
    try equal(system.bionic_gettid(), syscall(@as(c_long, 178)));
    try equal(-1, syscall(@as(c_long, -1)));
    try equal(c.ENOSYS, std.c._errno().*);
    var word: u32 = 1;
    try equal(-1, syscall(@as(c_long, 98), &word, @as(c_int, 128), @as(c_int, 0), @as(usize, 0), @as(usize, 0), @as(c_int, 0)));
    try equal(c.EAGAIN, std.c._errno().*);
    var pipe: [2]c_int = undefined;
    try equal(0, c.pipe(&pipe));
    defer _ = c.close(pipe[0]);
    defer _ = c.close(pipe[1]);
    try equal(5, c.write(pipe[1], "hello", 5));
    var count: extern struct { value: c_int = 0, guard: u32 = 0xa5a5a5a5 } = .{};
    try equal(0, system.bionic_ioctl(pipe[0], 0x541b, @intFromPtr(&count.value)));
    try equal(5, count.value);
    try equal(0xa5a5a5a5, count.guard);
    var enabled: c_int = 1;
    try equal(0, system.bionic_ioctl(pipe[0], 0x5421, @intFromPtr(&enabled)));
    try std.testing.expect(c.fcntl(pipe[0], c.F_GETFL) & c.O_NONBLOCK != 0);
    try equal(-1, system.bionic_ioctl(-1, @bitCast(@as(u32, 0x80045430)), 0));
    try equal(c.EBADF, std.c._errno().*);
}

test "prctl changes only the test thread name and restores it" {
    const prctl = function(*const fn (c_int, ...) callconv(.c) c_int, "prctl");
    var original: [16]u8 = undefined;
    try equal(0, prctl(16, &original, @as(c_ulong, 0), @as(c_ulong, 0), @as(c_ulong, 0)));
    defer _ = prctl(15, &original, @as(c_ulong, 0), @as(c_ulong, 0), @as(c_ulong, 0));
    try equal(0, prctl(15, @as([*:0]const u8, "dave-abi-test"), @as(c_ulong, 0), @as(c_ulong, 0), @as(c_ulong, 0)));
    var name: [16]u8 = undefined;
    try equal(0, prctl(16, &name, @as(c_ulong, 0), @as(c_ulong, 0), @as(c_ulong, 0)));
    try std.testing.expectEqualStrings("dave-abi-test", std.mem.sliceTo(&name, 0));
}

test "process memory reads preserve vectors, partial results and kernel errors" {
    const Iovec = extern struct { base: ?*anyopaque, length: usize };
    const read = function(*const fn (c_int, [*]const Iovec, c_ulong, [*]const Iovec, c_ulong, c_ulong) callconv(.c) isize, "process_vm_readv");
    const source = [_]u8{ 1, 2, 3, 4, 5, 6, 7, 8 };
    var output: [10]u8 = @splat(0xa5);
    const local = [_]Iovec{
        .{ .base = &output[1], .length = 3 },
        .{ .base = &output[4], .length = 5 },
    };
    const remote = [_]Iovec{
        .{ .base = @constCast(&source[0]), .length = 5 },
        .{ .base = @constCast(&source[5]), .length = 3 },
    };
    try equal(8, read(c.getpid(), &local, local.len, &remote, remote.len, 0));
    try std.testing.expectEqualSlices(u8, &source, output[1..9]);
    try equal(0xa5, output[0]);
    try equal(0xa5, output[9]);
    output = @splat(0xa5);
    try equal(0, read(c.getpid(), &local, 0, &remote, remote.len, 0));
    try equal(-1, read(c.getpid(), &local, local.len, &remote, remote.len, 1));
    try equal(c.EINVAL, std.c._errno().*);
    try std.testing.expect(std.mem.allEqual(u8, &output, 0xa5));

    const page_size: usize = @intCast(c.sysconf(c._SC_PAGESIZE));
    const inaccessible = c.mmap(null, page_size, c.PROT_NONE, c.MAP_PRIVATE | c.MAP_ANONYMOUS, -1, 0);
    try std.testing.expect(inaccessible != c.MAP_FAILED);
    defer _ = c.munmap(inaccessible, page_size);
    const bad = [_]Iovec{.{ .base = inaccessible, .length = 5 }};
    try equal(-1, read(c.getpid(), &local, local.len, &bad, bad.len, 0));
    try equal(c.EFAULT, std.c._errno().*);
    try std.testing.expect(std.mem.allEqual(u8, &output, 0xa5));
    try equal(-1, read(c.getpid(), &bad, bad.len, &remote, remote.len, 0));
    try equal(c.EFAULT, std.c._errno().*);

    const partial = [_]Iovec{ .{ .base = @constCast(&source[0]), .length = 3 }, bad[0] };
    try equal(3, read(c.getpid(), &local, local.len, &partial, partial.len, 0));
    try std.testing.expectEqualSlices(u8, source[0..3], output[1..4]);
    try equal(0xa5, output[0]);
    try std.testing.expect(std.mem.allEqual(u8, output[4..], 0xa5));
}
