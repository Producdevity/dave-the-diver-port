const std = @import("std");
const c = @cImport({
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("unistd.h");
    @cInclude("sys/syscall.h");
    @cInclude("linux/futex.h");
    @cInclude("time.h");
    @cInclude("errno.h");
});

// Counter encoding and contention protocol adapted from AOSP bionic/semaphore.cpp.
// See LICENSE for its BSD notice.
pub const Semaphore = extern struct { count: u32, reserved: [3]u32 };
pub const Timespec = c.struct_timespec;
pub const maximum: u32 = 0x3fffffff;

comptime {
    if (@import("builtin").cpu.arch != .aarch64 or @import("builtin").os.tag != .linux)
        @compileError("Android semaphores require Linux AArch64");
    std.debug.assert(@sizeOf(Semaphore) == 16 and @alignOf(Semaphore) == 4);
    std.debug.assert(@sizeOf(Timespec) == 16 and @offsetOf(Timespec, "tv_nsec") == 8);
}

fn fail(code: c_int) c_int {
    std.c._errno().* = code;
    return -1;
}

fn value(encoded: u32) i32 {
    return @as(i32, @bitCast(encoded)) >> 1;
}

fn decrement(sem: *Semaphore, contend: bool) bool {
    var old = @atomicLoad(u32, &sem.count, .seq_cst);
    while (value(old) > 0 or (contend and value(old) == 0)) {
        if (@cmpxchgWeak(u32, &sem.count, old, old -% 2, .seq_cst, .seq_cst)) |current| {
            old = current;
        } else return value(old) > 0;
    }
    return false;
}

pub export fn bionic_sem_init(sem: *Semaphore, shared: c_int, initial: u32) c_int {
    if (initial > maximum) return fail(c.EINVAL);
    @atomicStore(u32, &sem.count, (initial << 1) | @intFromBool(shared != 0), .seq_cst);
    return 0;
}

pub export fn bionic_sem_destroy(_: *Semaphore) c_int {
    return 0;
}

pub export fn bionic_sem_trywait(sem: *Semaphore) c_int {
    return if (decrement(sem, false)) 0 else fail(c.EAGAIN);
}

fn wait(sem: *Semaphore, deadline: ?*const Timespec) c_int {
    if (decrement(sem, false)) return 0;
    if (deadline) |end| {
        if (end.tv_nsec < 0 or end.tv_nsec >= 1000000000) return fail(c.EINVAL);
        if (end.tv_sec < 0) return fail(c.ETIMEDOUT);
    }
    const shared = @atomicLoad(u32, &sem.count, .seq_cst) & 1;
    const flags: c_int = c.FUTEX_WAIT_BITSET | (if (shared == 0) @as(c_int, c.FUTEX_PRIVATE_FLAG) else 0) | (if (deadline != null) @as(c_int, c.FUTEX_CLOCK_REALTIME) else 0);
    while (!decrement(sem, true)) {
        const result = c.syscall(c.SYS_futex, &sem.count, flags, @as(u32, 0xfffffffe) | shared, deadline, @as(?*anyopaque, null), @as(u32, 0xffffffff));
        if (result == -1 and std.c._errno().* != c.EAGAIN) return -1;
    }
    return 0;
}

pub export fn bionic_sem_wait(sem: *Semaphore) c_int {
    return wait(sem, null);
}

pub export fn bionic_sem_timedwait(sem: *Semaphore, deadline: *const Timespec) c_int {
    return wait(sem, deadline);
}

pub export fn bionic_sem_post(sem: *Semaphore) c_int {
    var old = @atomicLoad(u32, &sem.count, .seq_cst);
    while (true) {
        if (value(old) == maximum) return fail(c.EOVERFLOW);
        const next = if (value(old) < 0) 2 | (old & 1) else old + 2;
        if (@cmpxchgWeak(u32, &sem.count, old, next, .seq_cst, .seq_cst)) |current| {
            old = current;
            continue;
        }
        if (value(old) < 0) {
            const flags: c_int = c.FUTEX_WAKE | (if (old & 1 == 0) @as(c_int, c.FUTEX_PRIVATE_FLAG) else 0);
            _ = c.syscall(c.SYS_futex, &sem.count, flags, @as(c_int, 0x7fffffff));
        }
        return 0;
    }
}

pub export fn bionic_sem_getvalue(sem: *Semaphore, output: *c_int) c_int {
    output.* = @max(0, value(@atomicLoad(u32, &sem.count, .seq_cst)));
    return 0;
}

pub fn lookup(name: []const u8) ?usize {
    inline for (.{ "sem_init", "sem_destroy", "sem_wait", "sem_trywait", "sem_timedwait", "sem_post", "sem_getvalue" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(@This(), "bionic_" ++ symbol));
    }
    return null;
}
