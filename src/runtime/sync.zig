const std = @import("std");
const c = @cImport({
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("pthread.h");
    @cInclude("errno.h");
    @cInclude("time.h");
});
const allocator = std.heap.c_allocator;
const initializing = 0x7fff0001;
const ready = 0x7fff0002;
const destroyed = 0x7fff0003;

fn Storage(comptime words: usize) type {
    return extern struct {
        state: u32 = 0,
        reserved: [words - 1]u32 = @splat(0),
    };
}

pub const Mutex = Storage(10);
pub const Condition = Storage(12);
pub const RwLock = Storage(14);
pub const Timespec = c.struct_timespec;

fn Native(comptime T: type) type {
    return if (T == Mutex) c.pthread_mutex_t else if (T == Condition) c.pthread_cond_t else c.pthread_rwlock_t;
}

fn pointer(comptime T: type, guest: *T) *Native(T) {
    // Android's LP64 objects have only four-byte alignment.
    return @ptrFromInt(std.mem.readInt(usize, std.mem.asBytes(guest)[8..16], .little));
}

fn initialize(comptime T: type, value: *Native(T), flags: u32) c_int {
    if (T == Mutex) {
        if (flags & ~@as(u32, 0xc000) != 0 or flags == 0xc000) return c.EINVAL;
        var attr: c.pthread_mutexattr_t = undefined;
        var result = c.pthread_mutexattr_init(&attr);
        if (result != 0) return result;
        defer _ = c.pthread_mutexattr_destroy(&attr);
        const kind: c_int = switch (flags >> 14) {
            1 => c.PTHREAD_MUTEX_RECURSIVE,
            2 => c.PTHREAD_MUTEX_ERRORCHECK,
            else => c.PTHREAD_MUTEX_NORMAL,
        };
        result = c.pthread_mutexattr_settype(&attr, kind);
        return if (result == 0) c.pthread_mutex_init(value, &attr) else result;
    } else if (T == Condition) {
        if (flags & ~@as(u32, 2) != 0) return c.ENOTSUP;
        var attr: c.pthread_condattr_t = undefined;
        var result = c.pthread_condattr_init(&attr);
        if (result != 0) return result;
        defer _ = c.pthread_condattr_destroy(&attr);
        result = c.pthread_condattr_setclock(&attr, if (flags == 2) c.CLOCK_MONOTONIC else c.CLOCK_REALTIME);
        return if (result == 0) c.pthread_cond_init(value, &attr) else result;
    } else {
        if (flags != 0) return c.ENOTSUP;
        return c.pthread_rwlock_init(value, null);
    }
}

fn resolve(comptime T: type, guest: *T, output: **Native(T)) c_int {
    while (true) {
        const state = @atomicLoad(u32, &guest.state, .acquire);
        if (state == ready) {
            output.* = pointer(T, guest);
            return 0;
        }
        if (state == destroyed) return c.EINVAL;
        if (state == initializing) {
            std.Thread.yield() catch {};
            continue;
        }
        if (@cmpxchgStrong(u32, &guest.state, state, initializing, .acq_rel, .acquire) != null) continue;
        const value = allocator.create(Native(T)) catch {
            @atomicStore(u32, &guest.state, state, .release);
            return c.ENOMEM;
        };
        const result = initialize(T, value, state);
        if (result != 0) {
            allocator.destroy(value);
            @atomicStore(u32, &guest.state, state, .release);
            return result;
        }
        std.mem.writeInt(usize, std.mem.asBytes(guest)[8..16], @intFromPtr(value), .little);
        @atomicStore(u32, &guest.state, ready, .release);
        output.* = value;
        return 0;
    }
}

fn init(comptime T: type, guest: *T, flags: u32) c_int {
    guest.* = .{ .state = flags };
    var value: *Native(T) = undefined;
    return resolve(T, guest, &value);
}

fn destroy(comptime T: type, guest: *T) c_int {
    const state = @atomicLoad(u32, &guest.state, .acquire);
    if (state == destroyed or state == initializing) return c.EINVAL;
    if (state == ready) {
        const value = pointer(T, guest);
        const result = if (T == Mutex) c.pthread_mutex_destroy(value) else if (T == Condition) c.pthread_cond_destroy(value) else c.pthread_rwlock_destroy(value);
        if (result != 0) return result;
        allocator.destroy(value);
    }
    @atomicStore(u32, &guest.state, destroyed, .release);
    return 0;
}

pub export fn bionic_pthread_mutex_init(guest: *Mutex, attr: ?*const i64) c_int {
    const flags = if (attr) |a| a.* else 0;
    if (flags < 0 or flags & 15 > 2) return c.EINVAL;
    if (flags & ~@as(i64, 15) != 0) return c.ENOTSUP;
    return init(Mutex, guest, @as(u32, @intCast(flags)) << 14);
}

pub export fn bionic_pthread_mutex_destroy(guest: *Mutex) c_int {
    return destroy(Mutex, guest);
}

pub export fn bionic_pthread_mutex_lock(guest: *Mutex) c_int {
    var value: *c.pthread_mutex_t = undefined;
    const result = resolve(Mutex, guest, &value);
    return if (result == 0) c.pthread_mutex_lock(value) else result;
}

pub export fn bionic_pthread_mutex_trylock(guest: *Mutex) c_int {
    var value: *c.pthread_mutex_t = undefined;
    const result = resolve(Mutex, guest, &value);
    return if (result == 0) c.pthread_mutex_trylock(value) else result;
}

pub export fn bionic_pthread_mutex_unlock(guest: *Mutex) c_int {
    var value: *c.pthread_mutex_t = undefined;
    const result = resolve(Mutex, guest, &value);
    return if (result == 0) c.pthread_mutex_unlock(value) else result;
}

pub export fn bionic_pthread_mutexattr_init(attr: *i64) c_int {
    attr.* = 0;
    return 0;
}

pub export fn bionic_pthread_mutexattr_destroy(attr: *i64) c_int {
    attr.* = -1;
    return 0;
}

pub export fn bionic_pthread_mutexattr_settype(attr: *i64, kind: c_int) c_int {
    if (kind < 0 or kind > 2) return c.EINVAL;
    attr.* = (attr.* & ~@as(i64, 15)) | kind;
    return 0;
}

pub export fn bionic_pthread_cond_init(guest: *Condition, attr: ?*const i64) c_int {
    const flags = if (attr) |a| a.* else 0;
    if (flags != 0 and flags != 2) return c.ENOTSUP;
    return init(Condition, guest, @intCast(flags));
}

pub export fn bionic_pthread_cond_destroy(guest: *Condition) c_int {
    return destroy(Condition, guest);
}

pub export fn bionic_pthread_cond_signal(guest: *Condition) c_int {
    var value: *c.pthread_cond_t = undefined;
    const result = resolve(Condition, guest, &value);
    return if (result == 0) c.pthread_cond_signal(value) else result;
}

pub export fn bionic_pthread_cond_broadcast(guest: *Condition) c_int {
    var value: *c.pthread_cond_t = undefined;
    const result = resolve(Condition, guest, &value);
    return if (result == 0) c.pthread_cond_broadcast(value) else result;
}

pub export fn bionic_pthread_cond_wait(guest: *Condition, mutex: *Mutex) c_int {
    var condition: *c.pthread_cond_t = undefined;
    var lock: *c.pthread_mutex_t = undefined;
    var result = resolve(Condition, guest, &condition);
    if (result != 0) return result;
    result = resolve(Mutex, mutex, &lock);
    return if (result == 0) c.pthread_cond_wait(condition, lock) else result;
}

pub export fn bionic_pthread_cond_timedwait(guest: *Condition, mutex: *Mutex, deadline: *const Timespec) c_int {
    var condition: *c.pthread_cond_t = undefined;
    var lock: *c.pthread_mutex_t = undefined;
    var result = resolve(Condition, guest, &condition);
    if (result != 0) return result;
    result = resolve(Mutex, mutex, &lock);
    return if (result == 0) c.pthread_cond_timedwait(condition, lock, deadline) else result;
}

pub export fn bionic_pthread_condattr_init(attr: *i64) c_int {
    attr.* = 0;
    return 0;
}

pub export fn bionic_pthread_condattr_destroy(attr: *i64) c_int {
    attr.* = 0xdeada11d;
    return 0;
}

pub export fn bionic_pthread_condattr_setclock(attr: *i64, clock: c_int) c_int {
    if (clock != 0 and clock != 1) return c.EINVAL;
    attr.* = (attr.* & ~@as(i64, 2)) | (@as(i64, clock) << 1);
    return 0;
}

pub export fn bionic_pthread_rwlock_init(guest: *RwLock, attr: ?*const i64) c_int {
    if (attr != null and attr.?.* != 0) return c.ENOTSUP;
    return init(RwLock, guest, 0);
}

pub export fn bionic_pthread_rwlock_destroy(guest: *RwLock) c_int {
    return destroy(RwLock, guest);
}

pub export fn bionic_pthread_rwlock_rdlock(guest: *RwLock) c_int {
    var value: *c.pthread_rwlock_t = undefined;
    const result = resolve(RwLock, guest, &value);
    return if (result == 0) c.pthread_rwlock_rdlock(value) else result;
}

pub export fn bionic_pthread_rwlock_wrlock(guest: *RwLock) c_int {
    var value: *c.pthread_rwlock_t = undefined;
    const result = resolve(RwLock, guest, &value);
    return if (result == 0) c.pthread_rwlock_wrlock(value) else result;
}

pub export fn bionic_pthread_rwlock_unlock(guest: *RwLock) c_int {
    var value: *c.pthread_rwlock_t = undefined;
    const result = resolve(RwLock, guest, &value);
    return if (result == 0) c.pthread_rwlock_unlock(value) else result;
}
