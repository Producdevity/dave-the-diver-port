const std = @import("std");
const c = @cImport({
    @cInclude("sys/mman.h");
    @cInclude("sys/syscall.h");
});
extern fn guest_mmap(?*anyopaque, usize, c_int, c_int, c_int, i64) ?*anyopaque;
extern fn guest_madvise(?*anyopaque, usize, c_int) c_int;
extern fn guest_mprotect(?*anyopaque, usize, c_int) c_int;
extern fn guest_munmap(?*anyopaque, usize) c_int;
extern fn guest_syscall(c_long, c_long, c_long, c_long, c_long, c_long, c_long) c_long;
var claimed: ?c_int = null;
var observed: struct { operation: c_int, address: ?*anyopaque, length: usize, protection: c_int, flags: c_int, fd: c_int, offset: i64 } = undefined;
var packed_callbacks: usize = 0;

pub export fn dave_heap_memory_operation(operation: c_int, address: ?*anyopaque, length: usize, protection: c_int, flags: c_int, fd: c_int, offset: i64, result: *isize) c_int {
    observed = .{ .operation = operation, .address = address, .length = length, .protection = protection, .flags = flags, .fd = fd, .offset = offset };
    if (claimed != operation) return 0;
    result.* = 731;
    return 1;
}

pub export fn dave_packed_metadata(_: ?*anyopaque, _: usize, _: c_int) void {
    packed_callbacks += 1;
}

test "unclaimed guest mappings retain native protection and discard semantics" {
    claimed = null;
    const memory = guest_mmap(null, 4096, c.PROT_READ | c.PROT_WRITE, c.MAP_PRIVATE | c.MAP_ANONYMOUS, -1, 0);
    try std.testing.expect(memory != c.MAP_FAILED);
    defer std.debug.assert(guest_munmap(memory, 4096) == 0);
    const bytes: [*]u8 = @ptrCast(memory.?);
    bytes[0] = 71;
    try std.testing.expectEqual(@as(c_int, 0), guest_mprotect(memory, 4096, c.PROT_READ));
    try std.testing.expectEqual(@as(u8, 71), bytes[0]);
    try std.testing.expectEqual(@as(c_int, 0), guest_mprotect(memory, 4096, c.PROT_READ | c.PROT_WRITE));
    try std.testing.expectEqual(@as(c_int, 0), guest_madvise(memory, 4096, c.MADV_DONTNEED));
    try std.testing.expectEqual(@as(u8, 0), bytes[0]);
    try std.testing.expectEqual(@as(usize, 0), packed_callbacks);
}

test "managed interception preserves raw arguments and bypasses native operations" {
    defer claimed = null;
    const address: *anyopaque = @ptrFromInt(4096);
    inline for (.{ c.SYS_mprotect, c.SYS_madvise, c.SYS_munmap, c.SYS_mmap }) |operation| {
        claimed = operation;
        try std.testing.expectEqual(@as(c_long, 731), guest_syscall(operation, 4096, 8192, 3, 4, 5, 6));
        try std.testing.expectEqual(operation, observed.operation);
        try std.testing.expectEqual(address, observed.address.?);
        try std.testing.expectEqual(@as(usize, 8192), observed.length);
        try std.testing.expectEqual(@as(c_int, 3), observed.protection);
        try std.testing.expectEqual(@as(c_int, 4), observed.flags);
        try std.testing.expectEqual(@as(c_int, 5), observed.fd);
        try std.testing.expectEqual(@as(i64, 6), observed.offset);
    }
    claimed = c.SYS_mprotect;
    try std.testing.expectEqual(@as(c_int, 731), guest_mprotect(address, 4096, 1));
    claimed = c.SYS_madvise;
    try std.testing.expectEqual(@as(c_int, 731), guest_madvise(address, 4096, 4));
    claimed = c.SYS_munmap;
    try std.testing.expectEqual(@as(c_int, 731), guest_munmap(address, 4096));
    claimed = c.SYS_mmap;
    try std.testing.expectEqual(@as(usize, 731), @intFromPtr(guest_mmap(address, 4096, 3, 0x22, -1, 0).?));
}
