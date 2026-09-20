const std = @import("std");
const c = @cImport({
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("signal.h");
    @cInclude("pthread.h");
    @cInclude("errno.h");
});

pub const Set = u64;
pub const Stack = c.stack_t;
const host_signal = @extern(*const fn (c_int, usize) callconv(.c) usize, .{ .name = "signal" });

comptime {
    // Android and glibc share the Linux AArch64 alternate-stack layout.
    std.debug.assert(@sizeOf(Stack) == 24 and @alignOf(Stack) == 8);
    std.debug.assert(@offsetOf(Stack, "ss_sp") == 0 and @offsetOf(Stack, "ss_flags") == 8 and @offsetOf(Stack, "ss_size") == 16);
}

// Bionic LP64 puts flags before the handler and uses an eight-byte signal set.
pub const Action = extern struct {
    flags: c_int = 0,
    handler: usize = 0,
    mask: Set = 0,
    restorer: usize = 0,
};

fn nativeSet(mask: Set) c.sigset_t {
    var result = std.mem.zeroes(c.sigset_t);
    result.__val[0] = mask;
    return result;
}

fn bit(signal: c_int) ?Set {
    if (signal < 1 or signal > 64) {
        std.c._errno().* = c.EINVAL;
        return null;
    }
    return @as(Set, 1) << @as(u6, @intCast(signal - 1));
}

pub export fn bionic_sigemptyset(set: *Set) c_int {
    set.* = 0;
    return 0;
}

pub export fn bionic_sigfillset(set: *Set) c_int {
    set.* = std.math.maxInt(Set);
    return 0;
}

pub export fn bionic_sigaddset(set: *Set, signal: c_int) c_int {
    set.* |= bit(signal) orelse return -1;
    return 0;
}

pub export fn bionic_sigdelset(set: *Set, signal: c_int) c_int {
    set.* &= ~(bit(signal) orelse return -1);
    return 0;
}

pub export fn bionic_sigismember(set: *const Set, signal: c_int) c_int {
    return @intFromBool(set.* & (bit(signal) orelse return -1) != 0);
}

pub export fn bionic_sigaction(signal: c_int, action: ?*const Action, old: ?*Action) c_int {
    var native = std.mem.zeroes(c.struct_sigaction);
    var previous: c.struct_sigaction = undefined;
    if (action) |value| {
        native.sa_flags = value.flags;
        // SIG_IGN and SIG_ERR are unaligned function-pointer sentinels.
        @memcpy(std.mem.asBytes(&native.__sigaction_handler), std.mem.asBytes(&value.handler));
        native.sa_mask = nativeSet(value.mask);
        @memcpy(std.mem.asBytes(&native.sa_restorer), std.mem.asBytes(&value.restorer));
    }
    const result = c.sigaction(signal, if (action != null) &native else null, if (old != null) &previous else null);
    if (result == 0) if (old) |value| {
        value.* = .{
            .flags = previous.sa_flags,
            .handler = std.mem.bytesToValue(usize, std.mem.asBytes(&previous.__sigaction_handler)),
            .mask = previous.sa_mask.__val[0],
            .restorer = std.mem.bytesToValue(usize, std.mem.asBytes(&previous.sa_restorer)),
        };
    };
    return result;
}

pub export fn bionic_signal(signal: c_int, handler: usize) usize {
    return host_signal(signal, handler);
}

pub export fn bionic_sigaltstack(stack: ?*const Stack, old: ?*Stack) c_int {
    return c.sigaltstack(stack, old);
}

pub export fn bionic_sigprocmask(how: c_int, set: ?*const Set, old: ?*Set) c_int {
    var native = nativeSet(if (set) |value| value.* else 0);
    var previous: c.sigset_t = undefined;
    const result = c.sigprocmask(how, if (set != null) &native else null, if (old != null) &previous else null);
    if (result == 0) if (old) |value| {
        value.* = previous.__val[0];
    };
    return result;
}

pub export fn bionic_pthread_sigmask(how: c_int, set: ?*const Set, old: ?*Set) c_int {
    var native = nativeSet(if (set) |value| value.* else 0);
    var previous: c.sigset_t = undefined;
    const result = c.pthread_sigmask(how, if (set != null) &native else null, if (old != null) &previous else null);
    if (result == 0) if (old) |value| {
        value.* = previous.__val[0];
    };
    return result;
}

pub export fn bionic_sigpending(set: *Set) c_int {
    var native: c.sigset_t = undefined;
    const result = c.sigpending(&native);
    if (result == 0) set.* = native.__val[0];
    return result;
}

pub export fn bionic_sigsuspend(set: *const Set) c_int {
    const native = nativeSet(set.*);
    return c.sigsuspend(&native);
}
