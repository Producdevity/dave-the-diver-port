// Android attribute layout and operations derive from AOSP bionic; see LICENSE.
const std = @import("std");
const c = @cImport({
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("pthread.h");
    @cInclude("signal.h");
    @cInclude("errno.h");
});

pub const Thread = c.pthread_t;
pub const Key = c.pthread_key_t;
pub const Once = c.pthread_once_t;
pub const Start = *const fn (?*anyopaque) callconv(.c) ?*anyopaque;
var initialize_guest_tls: ?*const fn () callconv(.c) void = null;

pub fn configureGuestTls(initialize: *const fn () callconv(.c) void) void {
    initialize_guest_tls = initialize;
}

const GuestStart = struct { start: Start, argument: ?*anyopaque };

fn guestStart(raw: ?*anyopaque) callconv(.c) ?*anyopaque {
    const allocation: *GuestStart = @ptrCast(@alignCast(raw.?));
    const context = allocation.*;
    std.heap.c_allocator.destroy(allocation);
    initialize_guest_tls.?();
    return context.start(context.argument);
}
pub const Attributes = extern struct {
    flags: u32 = 0,
    stack_base: ?*anyopaque = null,
    stack_size: usize = 1024 * 1024 - 32 * 1024,
    guard_size: usize = 16 * 1024,
    sched_policy: i32 = 0,
    sched_priority: i32 = 0,
    reserved: [16]u8 = @splat(0),
};

comptime {
    std.debug.assert(@sizeOf(Attributes) == 56 and @offsetOf(Attributes, "stack_base") == 8);
    std.debug.assert(@sizeOf(Thread) == 8 and @sizeOf(Key) == 4 and @sizeOf(Once) == 4);
    std.debug.assert(c.PTHREAD_ONCE_INIT == 0);
}

pub export fn bionic_pthread_attr_init(attr: *Attributes) c_int {
    attr.* = .{};
    return 0;
}

pub export fn bionic_pthread_attr_destroy(attr: *Attributes) c_int {
    @memset(std.mem.asBytes(attr), 0x42);
    return 0;
}

pub export fn bionic_pthread_attr_setdetachstate(attr: *Attributes, state: c_int) c_int {
    if (state != 0 and state != 1) return c.EINVAL;
    attr.flags = (attr.flags & ~@as(u32, 1)) | @as(u32, @intCast(state));
    return 0;
}

pub export fn bionic_pthread_attr_setstacksize(attr: *Attributes, size: usize) c_int {
    if (size < 16384) return c.EINVAL;
    attr.stack_size = size;
    return 0;
}

pub export fn bionic_pthread_attr_getstack(attr: *const Attributes, base: *?*anyopaque, size: *usize) c_int {
    base.* = attr.stack_base;
    size.* = attr.stack_size;
    return 0;
}

fn configure(attr: *const Attributes, native: *c.pthread_attr_t) c_int {
    if (attr.flags & ~@as(u32, 0xd) != 0 or attr.flags & 0xc == 0xc) return c.EINVAL;
    if (attr.stack_size < 16384) return c.EINVAL;
    var result = c.pthread_attr_setdetachstate(native, if (attr.flags & 1 != 0) c.PTHREAD_CREATE_DETACHED else c.PTHREAD_CREATE_JOINABLE);
    if (result != 0) return result;
    result = c.pthread_attr_setguardsize(native, attr.guard_size);
    if (result != 0) return result;
    result = if (attr.stack_base) |base|
        c.pthread_attr_setstack(native, base, attr.stack_size)
    else
        c.pthread_attr_setstacksize(native, @max(attr.stack_size, c.PTHREAD_STACK_MIN));
    if (result != 0) return result;
    result = c.pthread_attr_setschedpolicy(native, attr.sched_policy);
    if (result != 0) return result;
    const param = c.struct_sched_param{ .sched_priority = attr.sched_priority };
    result = c.pthread_attr_setschedparam(native, &param);
    if (result != 0) return result;
    const inherit = attr.flags & 4 != 0 or (attr.flags & 8 == 0 and attr.sched_policy == c.SCHED_OTHER);
    return c.pthread_attr_setinheritsched(native, if (inherit) c.PTHREAD_INHERIT_SCHED else c.PTHREAD_EXPLICIT_SCHED);
}

pub export fn bionic_pthread_create(thread: *Thread, attr: ?*const Attributes, start: Start, argument: ?*anyopaque) c_int {
    var native: c.pthread_attr_t = undefined;
    var result = c.pthread_attr_init(&native);
    if (result != 0) return result;
    defer _ = c.pthread_attr_destroy(&native);
    const defaults = Attributes{};
    result = configure(attr orelse &defaults, &native);
    if (result != 0) return result;
    const context = if (initialize_guest_tls != null) std.heap.c_allocator.create(GuestStart) catch return c.ENOMEM else null;
    if (context) |entry| entry.* = .{ .start = start, .argument = argument };
    const entry_point: Start = if (context != null) guestStart else start;
    const entry_argument: ?*anyopaque = if (context) |entry| entry else argument;
    result = c.pthread_create(thread, &native, entry_point, entry_argument);
    const requested = attr orelse &defaults;
    if (result != c.EINVAL or requested.stack_base != null or
        requested.stack_size >= defaults.stack_size or requested.sched_policy != c.SCHED_OTHER or
        requested.sched_priority != 0)
    {
        if (result != 0) if (context) |entry| std.heap.c_allocator.destroy(entry);
        return result;
    }

    // Native static TLS can exceed a small Android stack; reuse the default budget.
    result = c.pthread_attr_setstacksize(&native, defaults.stack_size);
    if (result == 0) result = c.pthread_create(thread, &native, entry_point, entry_argument);
    if (result != 0) if (context) |entry| std.heap.c_allocator.destroy(entry);
    return result;
}

pub export fn bionic_pthread_getattr_np(thread: Thread, attr: *Attributes) c_int {
    var native: c.pthread_attr_t = undefined;
    var result = c.pthread_getattr_np(thread, &native);
    if (result != 0) return result;
    defer _ = c.pthread_attr_destroy(&native);
    var output = Attributes{};
    result = c.pthread_attr_getstack(&native, &output.stack_base, &output.stack_size);
    if (result != 0) return result;
    result = c.pthread_attr_getguardsize(&native, &output.guard_size);
    if (result != 0) return result;
    result = c.pthread_attr_getschedpolicy(&native, &output.sched_policy);
    if (result != 0) return result;
    var param: c.struct_sched_param = undefined;
    result = c.pthread_attr_getschedparam(&native, &param);
    if (result != 0) return result;
    output.sched_priority = param.sched_priority;
    var state: c_int = undefined;
    result = c.pthread_attr_getdetachstate(&native, &state);
    if (result != 0) return result;
    if (state == c.PTHREAD_CREATE_DETACHED) output.flags |= 1;
    result = c.pthread_attr_getinheritsched(&native, &state);
    if (result != 0) return result;
    output.flags |= if (state == c.PTHREAD_INHERIT_SCHED) @as(u32, 4) else 8;
    attr.* = output;
    return 0;
}

pub export fn bionic_pthread_join(thread: Thread, value: ?*?*anyopaque) c_int {
    return c.pthread_join(thread, value);
}

pub export fn bionic_pthread_detach(thread: Thread) c_int {
    return c.pthread_detach(thread);
}

pub export fn bionic_pthread_self() Thread {
    return c.pthread_self();
}

pub export fn bionic_pthread_equal(first: Thread, second: Thread) c_int {
    return c.pthread_equal(first, second);
}

pub export fn bionic_pthread_exit(value: ?*anyopaque) noreturn {
    c.pthread_exit(value);
}

pub export fn bionic_pthread_setname_np(thread: Thread, name: [*:0]const u8) c_int {
    return c.pthread_setname_np(thread, name);
}

pub export fn bionic_pthread_kill(thread: Thread, signal: c_int) c_int {
    return c.pthread_kill(thread, signal);
}

pub export fn bionic_pthread_key_create(key: *Key, destructor: ?*const fn (?*anyopaque) callconv(.c) void) c_int {
    return c.pthread_key_create(key, destructor);
}

pub export fn bionic_pthread_key_delete(key: Key) c_int {
    return c.pthread_key_delete(key);
}

pub export fn bionic_pthread_getspecific(key: Key) ?*anyopaque {
    return c.pthread_getspecific(key);
}

pub export fn bionic_pthread_setspecific(key: Key, value: ?*const anyopaque) c_int {
    return c.pthread_setspecific(key, value);
}

pub export fn bionic_pthread_once(control: *Once, initialize: *const fn () callconv(.c) void) c_int {
    return c.pthread_once(control, initialize);
}

pub fn lookup(name: []const u8) ?usize {
    inline for (.{ "pthread_attr_init", "pthread_attr_destroy", "pthread_attr_setdetachstate", "pthread_attr_setstacksize", "pthread_attr_getstack", "pthread_create", "pthread_getattr_np", "pthread_join", "pthread_detach", "pthread_self", "pthread_equal", "pthread_exit", "pthread_setname_np", "pthread_kill", "pthread_key_create", "pthread_key_delete", "pthread_getspecific", "pthread_setspecific", "pthread_once" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(@This(), "bionic_" ++ symbol));
    }
    return null;
}
