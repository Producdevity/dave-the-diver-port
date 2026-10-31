/// Set by the player once the bridge loads: keeps compressed-page stores off a buffer for a syscall.
pub var prepare: ?*const fn (?*const anyopaque, usize) callconv(.c) void = null;

// Compressed guest pages are restored by a userspace fault; the kernel would return EFAULT instead.
pub fn touch(buffer: ?*const anyopaque, length: usize) void {
    const start = @intFromPtr(buffer orelse return);
    if (length == 0) return;
    if (prepare) |pin| pin(buffer, length);
    var page = start & ~@as(usize, 4095);
    const last = start + length - 1;
    while (page <= last) : (page += 4096) {
        const address = @max(page, start);
        _ = @as(*const volatile u8, @ptrFromInt(address)).*;
    }
}

test "touches every page of a buffer" {
    var buffer: [3 * 4096]u8 = undefined;
    touch(&buffer, buffer.len);
    touch(null, 10);
    touch(&buffer, 0);
}
