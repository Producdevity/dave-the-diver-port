const std = @import("std");
const c = @cImport({
    @cInclude("signal.h");
    @cInclude("stdlib.h");
});
pub const Buffer = [32]u64;
threadlocal var thread_cookie: u64 = 0;

comptime {
    if (@import("builtin").os.tag != .linux or @import("builtin").cpu.arch != .aarch64)
        @compileError("Jump buffers require Linux AArch64");
    std.debug.assert(@sizeOf(Buffer) == 256 and @alignOf(Buffer) == 8);
}

fn cookie() u64 {
    if (thread_cookie == 0) thread_cookie = (std.crypto.random.int(u64) & ~@as(u64, 1)) | 2;
    return thread_cookie;
}

pub export fn bionic_jump_prepare(buffer: *Buffer, save_mask: c_int) u64 {
    const saved_errno = std.c._errno().*;
    defer std.c._errno().* = saved_errno;
    const key = cookie();
    buffer[0] = key | @as(u64, @intFromBool(save_mask != 0));
    buffer[1] = 0;
    if (save_mask != 0) {
        var mask: c.sigset_t = undefined;
        if (c.sigprocmask(0, null, &mask) != 0) c.abort();
        buffer[1] = mask.__val[0];
    }
    return key;
}

pub export fn bionic_jump_validate(buffer: *const Buffer) u64 {
    const saved_errno = std.c._errno().*;
    defer std.c._errno().* = saved_errno;
    var checksum: u64 = 0;
    for (buffer[0..24]) |word| checksum ^= word;
    const key = buffer[0] & ~@as(u64, 1);
    if (checksum != buffer[24] or key != cookie()) {
        std.debug.print("Invalid Android jump buffer\n", .{});
        c.abort();
    }
    if (buffer[0] & 1 != 0) {
        var mask = std.mem.zeroes(c.sigset_t);
        mask.__val[0] = buffer[1];
        if (c.sigprocmask(c.SIG_SETMASK, &mask, null) != 0) c.abort();
    }
    return key;
}

// Call from guest/C code declared returns_twice; Zig callers cannot model it.
pub extern fn bionic_setjmp(buffer: *Buffer) c_int;
pub extern fn bionic__setjmp(buffer: *Buffer) c_int;
pub extern fn bionic_sigsetjmp(buffer: *Buffer, save_mask: c_int) c_int;
pub extern fn bionic_longjmp(buffer: *Buffer, value: c_int) noreturn;
pub extern fn bionic__longjmp(buffer: *Buffer, value: c_int) noreturn;
pub extern fn bionic_siglongjmp(buffer: *Buffer, value: c_int) noreturn;

pub fn lookup(name: []const u8) ?usize {
    inline for (.{ "setjmp", "_setjmp", "sigsetjmp", "longjmp", "_longjmp", "siglongjmp" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(@This(), "bionic_" ++ symbol));
    }
    return null;
}
