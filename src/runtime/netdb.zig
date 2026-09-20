const std = @import("std");
const c = @cImport({
    @cUndef("_FORTIFY_SOURCE");
    @cDefine("_FORTIFY_SOURCE", "0");
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("netdb.h");
    @cInclude("stdlib.h");
    @cInclude("string.h");
    @cInclude("errno.h");
});

pub const AddrInfo = extern struct {
    flags: c_int = 0,
    family: c_int = 0,
    socktype: c_int = 0,
    protocol: c_int = 0,
    addrlen: c_uint = 0,
    canonname: ?[*:0]u8 = null,
    addr: ?*anyopaque = null,
    next: ?*AddrInfo = null,
};

comptime {
    if (@import("builtin").cpu.arch != .aarch64 or @import("builtin").os.tag != .linux)
        @compileError("Resolver adapters require Linux AArch64");
    std.debug.assert(@sizeOf(AddrInfo) == 48 and @alignOf(AddrInfo) == 8);
    std.debug.assert(@offsetOf(AddrInfo, "canonname") == 24 and @offsetOf(AddrInfo, "addr") == 32 and @offsetOf(AddrInfo, "next") == 40);
    std.debug.assert(@sizeOf(c.socklen_t) == 4);
    std.debug.assert(c.AI_PASSIVE == 1 and c.AI_CANONNAME == 2 and c.AI_NUMERICHOST == 4);
}

fn androidError(result: c_int) c_int {
    return switch (result) {
        0 => 0,
        c.EAI_ADDRFAMILY => 1,
        c.EAI_AGAIN => 2,
        c.EAI_BADFLAGS => 3,
        c.EAI_FAIL => 4,
        c.EAI_FAMILY => 5,
        c.EAI_MEMORY => 6,
        c.EAI_NODATA => 7,
        c.EAI_NONAME => 8,
        c.EAI_SERVICE => 9,
        c.EAI_SOCKTYPE => 10,
        c.EAI_SYSTEM => 11,
        c.EAI_OVERFLOW => 14,
        else => 4,
    };
}

pub export fn bionic_freeaddrinfo(first: ?*AddrInfo) void {
    var cursor = first;
    while (cursor) |entry| {
        cursor = entry.next;
        c.free(entry.addr);
        c.free(entry.canonname);
        std.heap.c_allocator.destroy(entry);
    }
}

pub export fn bionic_getaddrinfo(node: ?[*:0]const u8, service: ?[*:0]const u8, hints: ?*const AddrInfo, result: *?*AddrInfo) c_int {
    result.* = null;
    if (node == null and service == null) return 8;
    // Explicit zero hints avoid glibc's non-POSIX defaults for a null hints pointer.
    var native_hints: c.struct_addrinfo = std.mem.zeroes(c.struct_addrinfo);
    var flags: c_int = 0;
    if (hints) |hint| {
        if (hint.addrlen != 0 or hint.canonname != null or hint.addr != null or hint.next != null) return 12;
        if (hint.flags & ~@as(c_int, 0x40f) != 0) return 3;
        if (hint.family != c.AF_UNSPEC and hint.family != c.AF_INET and hint.family != c.AF_INET6) return 5;
        if (hint.family != c.AF_UNSPEC and hint.protocol != 0) {
            if (hint.socktype == c.SOCK_STREAM and hint.protocol != c.IPPROTO_TCP) return 12;
            if (hint.socktype == c.SOCK_DGRAM and hint.protocol != c.IPPROTO_UDP) return 12;
        }
        flags = hint.flags;
        native_hints.ai_flags = flags & 7;
        if (flags & 8 != 0) native_hints.ai_flags |= c.AI_NUMERICSERV;
        if (flags & 0x400 != 0) native_hints.ai_flags |= c.AI_ADDRCONFIG;
        native_hints.ai_family = hint.family;
        native_hints.ai_socktype = hint.socktype;
        native_hints.ai_protocol = hint.protocol;
    }
    var native: [*c]c.struct_addrinfo = null;
    const status = c.getaddrinfo(node, service, &native_hints, &native);
    if (status != 0) return androidError(status);
    defer c.freeaddrinfo(native);
    var head: ?*AddrInfo = null;
    var tail = &head;
    var transferred = false;
    defer if (!transferred) bionic_freeaddrinfo(head);
    var cursor = native;
    while (cursor != null) : (cursor = cursor.*.ai_next) {
        const entry = std.heap.c_allocator.create(AddrInfo) catch return 6;
        entry.* = .{
            .flags = flags,
            .family = cursor.*.ai_family,
            .socktype = cursor.*.ai_socktype,
            .protocol = cursor.*.ai_protocol,
            .addrlen = cursor.*.ai_addrlen,
        };
        tail.* = entry;
        tail = &entry.next;
        if (entry.addrlen != 0) {
            entry.addr = c.malloc(entry.addrlen) orelse return 6;
            _ = c.memcpy(entry.addr, cursor.*.ai_addr, entry.addrlen);
        }
        if (cursor.*.ai_canonname != null) {
            const name = c.strdup(cursor.*.ai_canonname);
            if (name == null) return 6;
            entry.canonname = @ptrCast(name);
        }
    }
    result.* = head;
    transferred = true;
    return 0;
}

fn copyName(destination: [*]u8, length: usize, value: []const u8) bool {
    if (value.len >= length) return false;
    @memcpy(destination[0..value.len], value);
    destination[value.len] = 0;
    return true;
}

fn numericAddress(family: c_int, bytes: [*]const u8) bool {
    if (family == c.AF_INET) return bytes[4] == 0 or bytes[4] >= 224;
    const ip = bytes[8..24];
    if (ip[0] != 0) return ip[0] == 0xff or (ip[0] == 0xfe and ip[1] & 0xc0 == 0x80);
    const mapped = std.mem.allEqual(u8, ip[0..10], 0) and ip[10] == 0xff and ip[11] == 0xff;
    const loopback = std.mem.allEqual(u8, ip[0..15], 0) and ip[15] == 1;
    const well_known = std.mem.eql(u8, ip[0..12], &.{ 0, 0x64, 0xff, 0x9b, 0, 0, 0, 0, 0, 0, 0, 0 });
    return !mapped and !loopback and !well_known;
}

pub export fn bionic_getnameinfo(address: *const anyopaque, address_length: c_uint, host: ?[*]u8, host_length: usize, service: ?[*]u8, service_length: usize, flags: c_int) c_int {
    if (address_length < 2) return 5;
    const sa: *const c.struct_sockaddr = @ptrCast(@alignCast(address));
    const bytes: [*]const u8 = @ptrCast(address);
    // Android's size_t entry point narrows to socklen_t in its family helpers.
    const host_size: c.socklen_t = @truncate(host_length);
    const service_size: c.socklen_t = @truncate(service_length);
    if (sa.sa_family == c.AF_UNIX) {
        if (service != null and service_size != 0) service.?[0] = 0;
        if (host != null and host_size != 0) {
            const path = std.mem.sliceTo(bytes[2..@min(address_length, 110)], 0);
            const count = @min(path.len, host_size - 1);
            @memcpy(host.?[0..count], path[0..count]);
            host.?[count] = 0;
        }
        return 0;
    }
    const required: usize = switch (sa.sa_family) {
        c.AF_INET => 16,
        c.AF_INET6 => 28,
        else => return 5,
    };
    if (address_length < required) return 5;
    if (service != null and service_size != 0) {
        var buffer: [1025]u8 = undefined;
        var native_flags: c_int = 0;
        if (flags & 8 != 0) native_flags |= c.NI_NUMERICSERV;
        if (flags & 16 != 0) native_flags |= c.NI_DGRAM;
        const status = c.getnameinfo(sa, address_length, null, 0, &buffer, buffer.len, native_flags);
        if (status != 0) return androidError(status);
        if (!copyName(service.?, service_size, std.mem.sliceTo(&buffer, 0))) return 6;
    }
    if (host == null or host_size == 0) return 0;
    const numeric = flags & 2 != 0 or numericAddress(sa.sa_family, bytes);
    if (numeric and flags & 4 != 0) return 8;
    var buffer: [1025]u8 = undefined;
    if (!numeric) {
        const status = c.getnameinfo(sa, address_length, &buffer, buffer.len, null, 0, c.NI_NAMEREQD);
        if (status == 0) return if (copyName(host.?, host_size, std.mem.sliceTo(&buffer, 0))) 0 else 6;
        if (flags & 4 != 0) return 8;
    }
    const status = c.getnameinfo(sa, address_length, &buffer, buffer.len, null, 0, c.NI_NUMERICHOST);
    if (status != 0) return androidError(status);
    if (copyName(host.?, host_size, std.mem.sliceTo(&buffer, 0))) return 0;
    if (sa.sa_family == c.AF_INET6) return 14;
    if (numeric) return 6;
    std.c._errno().* = c.ENOSPC;
    return 11;
}

pub fn lookup(name: []const u8) ?usize {
    if (std.mem.eql(u8, name, "getaddrinfo")) return @intFromPtr(&bionic_getaddrinfo);
    if (std.mem.eql(u8, name, "freeaddrinfo")) return @intFromPtr(&bionic_freeaddrinfo);
    if (std.mem.eql(u8, name, "getnameinfo")) return @intFromPtr(&bionic_getnameinfo);
    return null;
}
