const std = @import("std");
const c = @cImport({
    @cUndef("_FORTIFY_SOURCE");
    @cDefine("_FORTIFY_SOURCE", "0");
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("unistd.h");
    @cInclude("stdlib.h");
    @cInclude("sched.h");
    @cInclude("sys/resource.h");
    @cInclude("sys/utsname.h");
    @cInclude("sys/auxv.h");
    @cInclude("sys/syscall.h");
    @cInclude("sys/ioctl.h");
    @cInclude("sys/prctl.h");
    @cInclude("sys/uio.h");
    @cInclude("net/if.h");
    @cInclude("errno.h");
});

pub const Utsname = c.struct_utsname;
pub const Property = opaque {};
const PropertyEntry = struct { name: [:0]const u8, value: [:0]const u8 };
// Only the implemented guest ABI is advertised; Android firmware properties are absent.
const properties = [_]PropertyEntry{
    .{ .name = "ro.product.cpu.abi", .value = "arm64-v8a" },
    .{ .name = "ro.product.cpu.abilist", .value = "arm64-v8a" },
    .{ .name = "ro.product.cpu.abilist64", .value = "arm64-v8a" },
};

pub export fn bionic___system_property_find(name: [*:0]const u8) ?*const Property {
    for (&properties) |*entry| {
        if (std.mem.eql(u8, std.mem.span(name), entry.name)) return @ptrCast(entry);
    }
    return null;
}

fn propertyEntry(property: *const Property) *const PropertyEntry {
    return @ptrCast(@alignCast(property));
}

pub export fn bionic___system_property_serial(property: *const Property) u32 {
    return @as(u32, @intCast(propertyEntry(property).value.len)) << 24;
}

pub export fn bionic___system_property_read_callback(property: *const Property, callback: *const fn (?*anyopaque, [*:0]const u8, [*:0]const u8, u32) callconv(.c) void, cookie: ?*anyopaque) void {
    const entry = propertyEntry(property);
    callback(cookie, entry.name.ptr, entry.value.ptr, bionic___system_property_serial(property));
}

pub export fn bionic___system_property_read(property: *const Property, name: ?[*]u8, output: [*]u8) c_int {
    const entry = propertyEntry(property);
    if (name) |buffer| {
        @memcpy(buffer[0..entry.name.len], entry.name);
        buffer[entry.name.len] = 0;
    }
    @memcpy(output[0..entry.value.len], entry.value);
    output[entry.value.len] = 0;
    return @intCast(entry.value.len);
}

pub export fn bionic___system_property_get(name: [*:0]const u8, output: [*]u8) c_int {
    if (bionic___system_property_find(name)) |property|
        return bionic___system_property_read(property, null, output);
    output[0] = 0;
    return 0;
}
comptime {
    if (@import("builtin").cpu.arch != .aarch64 or @import("builtin").os.tag != .linux)
        @compileError("System query forwarding requires Linux AArch64");
    std.debug.assert(@sizeOf(Utsname) == 390 and @alignOf(Utsname) == 1);
    for (.{ "sysname", "nodename", "release", "version", "machine", "domainname" }, 0..) |name, i| {
        std.debug.assert(@offsetOf(Utsname, name) == i * 65);
    }
    std.debug.assert(@sizeOf(c.pid_t) == 4 and @sizeOf(c.uid_t) == 4 and @sizeOf(c.gid_t) == 4);
    std.debug.assert(c.PRIO_PROCESS == 0 and c.PRIO_PGRP == 1 and c.PRIO_USER == 2);
    std.debug.assert(c.SYS_futex == 98 and c.SYS_sched_setaffinity == 122 and c.SYS_sched_getaffinity == 123);
    std.debug.assert(c.SYS_gettid == 178 and c.SYS_process_vm_readv == 270);
    std.debug.assert(c.PR_SET_NAME == 15 and c.PR_GET_NAME == 16);
    std.debug.assert(c.FIONREAD == 0x541b and c.FIONBIO == 0x5421);
    std.debug.assert(c.SIOCGIFCONF == 0x8912 and c.SIOCGIFFLAGS == 0x8913 and c.SIOCGIFADDR == 0x8915);
    std.debug.assert(@sizeOf(c.struct_iovec) == 16 and @alignOf(c.struct_iovec) == 8);
    std.debug.assert(@offsetOf(c.struct_iovec, "iov_base") == 0 and @offsetOf(c.struct_iovec, "iov_len") == 8);
    std.debug.assert(@sizeOf(c.struct_ifreq) == 40 and @offsetOf(c.struct_ifreq, "ifr_ifru") == 16);
    std.debug.assert(@sizeOf(c.struct_ifconf) == 16 and @offsetOf(c.struct_ifconf, "ifc_ifcu") == 8);
}

pub export fn bionic_sysconf(name: c_int) c_long {
    // Android IDs used by the original Unity/IL2CPP binaries differ from glibc.
    const native: c_int = switch (name) {
        0x27, 0x28 => c._SC_PAGESIZE,
        0x61 => c._SC_NPROCESSORS_ONLN,
        else => {
            std.c._errno().* = c.EINVAL;
            return -1;
        },
    };
    return c.sysconf(native);
}

pub export fn bionic_gettid() c_int {
    // gettid's glibc symbol is newer than the supported glibc 2.17 baseline.
    return @intCast(c.syscall(c.SYS_gettid));
}

pub export fn bionic_ioctl(fd: c_int, request: c_int, argument: usize) c_int {
    // Android's request is 32-bit; ioctl forwards the guest's kernel-layout buffer.
    return c.ioctl(fd, @as(c_ulong, @as(c_uint, @bitCast(request))), argument);
}

pub fn lookup(name: []const u8) ?usize {
    if (std.mem.eql(u8, name, "__system_property_get")) return @intFromPtr(&bionic___system_property_get);
    if (std.mem.eql(u8, name, "__system_property_find")) return @intFromPtr(&bionic___system_property_find);
    if (std.mem.eql(u8, name, "__system_property_read")) return @intFromPtr(&bionic___system_property_read);
    if (std.mem.eql(u8, name, "__system_property_read_callback")) return @intFromPtr(&bionic___system_property_read_callback);
    if (std.mem.eql(u8, name, "__system_property_serial")) return @intFromPtr(&bionic___system_property_serial);
    if (std.mem.eql(u8, name, "environ")) return @intFromPtr(&c.environ);
    if (std.mem.eql(u8, name, "sysconf")) return @intFromPtr(&bionic_sysconf);
    if (std.mem.eql(u8, name, "gettid")) return @intFromPtr(&bionic_gettid);
    if (std.mem.eql(u8, name, "ioctl")) return @intFromPtr(&bionic_ioctl);
    inline for (.{ "getpid", "getuid", "geteuid", "getegid", "getenv", "setenv", "unsetenv", "sched_yield", "getpriority", "setpriority", "getauxval", "uname", "gethostname", "isatty", "syscall", "prctl", "process_vm_readv" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(c, symbol));
    }
    return null;
}
