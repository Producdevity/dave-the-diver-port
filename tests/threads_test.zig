const std = @import("std");
const threads = @import("threads");
const c = @cImport({
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("pthread.h");
    @cInclude("errno.h");
});
const equal = std.testing.expectEqual;
threadlocal var tls_padding: [160 * 1024]u8 = @splat(0);

fn smallStackWorker(raw: ?*anyopaque) callconv(.c) ?*anyopaque {
    @memset(&tls_padding, 0xa5);
    const observed: *threads.Attributes = @ptrCast(@alignCast(raw.?));
    success(threads.bionic_pthread_getattr_np(threads.bionic_pthread_self(), observed));
    std.mem.doNotOptimizeAway(&tls_padding);
    return raw;
}

test "small Android stacks accommodate native static TLS" {
    const attr = threads.Attributes{ .stack_size = 96 * 1024 };
    var observed: threads.Attributes = undefined;
    var handle: threads.Thread = undefined;
    try equal(0, threads.bionic_pthread_create(&handle, &attr, smallStackWorker, &observed));
    var result: ?*anyopaque = null;
    success(threads.bionic_pthread_join(handle, &result));
    try equal(@as(?*anyopaque, &observed), result);
    try std.testing.expect(observed.stack_size >= attr.stack_size);
    try equal(attr.guard_size, observed.guard_size);
}

test "caller-provided stacks are never enlarged" {
    const stack = try std.heap.page_allocator.alloc(u8, 96 * 1024);
    defer std.heap.page_allocator.free(stack);
    const attr = threads.Attributes{ .stack_base = stack.ptr, .stack_size = stack.len };
    var observed: threads.Attributes = undefined;
    var handle: threads.Thread = undefined;
    try equal(c.EINVAL, threads.bionic_pthread_create(&handle, &attr, smallStackWorker, &observed));
}

fn success(result: c_int) void {
    std.debug.assert(result == 0);
}

test "Android thread attributes preserve layout and reject invalid settings" {
    try equal(56, @sizeOf(threads.Attributes));
    try equal(8, @offsetOf(threads.Attributes, "stack_base"));
    try equal(16, @offsetOf(threads.Attributes, "stack_size"));
    try equal(24, @offsetOf(threads.Attributes, "guard_size"));
    try equal(32, @offsetOf(threads.Attributes, "sched_policy"));
    try equal(40, @offsetOf(threads.Attributes, "reserved"));
    var attr: threads.Attributes = undefined;
    success(threads.bionic_pthread_attr_init(&attr));
    const copy = attr;
    try equal(c.EINVAL, threads.bionic_pthread_attr_setstacksize(&attr, 1024));
    try equal(copy.stack_size, attr.stack_size);
    try equal(c.EINVAL, threads.bionic_pthread_attr_setdetachstate(&attr, 2));
    try equal(copy.flags, attr.flags);
    success(threads.bionic_pthread_attr_setdetachstate(&attr, 1));
    try equal(1, attr.flags);
    success(threads.bionic_pthread_attr_setdetachstate(&attr, 0));
    try equal(0, attr.flags);
    success(threads.bionic_pthread_attr_destroy(&attr));
    for (std.mem.asBytes(&attr)) |byte| try equal(0x42, byte);
}

const Group = struct {
    key: threads.Key = undefined,
    once: threads.Once = 0,
    gate: std.Thread.ResetEvent = .{},
};
var once_calls: usize = 0;
fn initializeOnce() callconv(.c) void {
    once_calls += 1;
}

const Worker = struct {
    group: *Group,
    explicit_exit: bool = false,
    destroyed: bool = false,
    observed: threads.Attributes = .{},
    id: threads.Thread = undefined,

    fn destroy(raw: ?*anyopaque) callconv(.c) void {
        const self: *@This() = @ptrCast(@alignCast(raw.?));
        self.destroyed = true;
    }

    fn run(raw: ?*anyopaque) callconv(.c) ?*anyopaque {
        const self: *@This() = @ptrCast(@alignCast(raw.?));
        self.group.gate.wait();
        self.id = threads.bionic_pthread_self();
        success(threads.bionic_pthread_setspecific(self.group.key, self));
        std.debug.assert(threads.bionic_pthread_getspecific(self.group.key) == @as(?*anyopaque, self));
        std.debug.assert(threads.bionic_pthread_equal(self.id, threads.bionic_pthread_self()) != 0);
        success(threads.bionic_pthread_once(&self.group.once, initializeOnce));
        success(threads.bionic_pthread_getattr_np(self.id, &self.observed));
        var local: u8 = 0;
        const address = @intFromPtr(&local);
        const base = @intFromPtr(self.observed.stack_base.?);
        std.debug.assert(address >= base and address - base < self.observed.stack_size);
        success(threads.bionic_pthread_setname_np(self.id, "dave-thread"));
        var name: [16]u8 = undefined;
        success(c.pthread_getname_np(self.id, &name, name.len));
        std.debug.assert(std.mem.eql(u8, std.mem.sliceTo(&name, 0), "dave-thread"));
        success(threads.bionic_pthread_kill(self.id, 0));
        if (self.explicit_exit) threads.bionic_pthread_exit(raw);
        return raw;
    }
};

test "created workers translate stacks and preserve TLS destructors, once and return values" {
    once_calls = 0;
    var group = Group{};
    success(threads.bionic_pthread_key_create(&group.key, Worker.destroy));
    defer success(threads.bionic_pthread_key_delete(group.key));
    var attr = threads.Attributes{};
    success(threads.bionic_pthread_attr_setstacksize(&attr, 512 * 1024));
    var workers: [8]Worker = undefined;
    var handles: [8]threads.Thread = undefined;
    for (&workers, &handles, 0..) |*worker, *handle, index| {
        worker.* = .{ .group = &group, .explicit_exit = index % 2 == 0 };
        success(threads.bionic_pthread_create(handle, &attr, Worker.run, worker));
    }
    group.gate.set();
    for (&workers, handles) |*worker, handle| {
        var result: ?*anyopaque = null;
        success(threads.bionic_pthread_join(handle, &result));
        try equal(@as(?*anyopaque, worker), result);
        try std.testing.expect(worker.destroyed);
        try std.testing.expect(worker.observed.stack_size >= 512 * 1024);
        try equal(attr.guard_size, worker.observed.guard_size);
        try equal(handle, worker.id);
    }
    try equal(1, once_calls);
    try equal(null, threads.bionic_pthread_getspecific(group.key));
}

test "null attributes use Android default stack budget" {
    var group = Group{};
    success(threads.bionic_pthread_key_create(&group.key, Worker.destroy));
    defer success(threads.bionic_pthread_key_delete(group.key));
    var worker = Worker{ .group = &group };
    var handle: threads.Thread = undefined;
    success(threads.bionic_pthread_create(&handle, null, Worker.run, &worker));
    group.gate.set();
    success(threads.bionic_pthread_join(handle, null));
    try equal((threads.Attributes{}).stack_size, worker.observed.stack_size);
    try equal((threads.Attributes{}).guard_size, worker.observed.guard_size);
    try std.testing.expect(worker.destroyed);
}

test "main thread stack query contains the current frame" {
    var attr: threads.Attributes = undefined;
    success(threads.bionic_pthread_getattr_np(threads.bionic_pthread_self(), &attr));
    var base: ?*anyopaque = null;
    var size: usize = 0;
    success(threads.bionic_pthread_attr_getstack(&attr, &base, &size));
    try std.testing.expect(@intFromPtr(&attr) >= @intFromPtr(base.?));
    try std.testing.expect(@intFromPtr(&attr) - @intFromPtr(base.?) < size);
    success(threads.bionic_pthread_attr_destroy(&attr));
}

test "invalid creation attributes preserve output handle" {
    var attr = threads.Attributes{ .flags = 0xc };
    var handle: threads.Thread = 123;
    try equal(c.EINVAL, threads.bionic_pthread_create(&handle, &attr, Worker.run, null));
    try equal(123, handle);
    attr = .{ .stack_size = 1 };
    try equal(c.EINVAL, threads.bionic_pthread_create(&handle, &attr, Worker.run, null));
    try equal(123, handle);
}

const Detached = struct {
    key: threads.Key = undefined,
    gate: std.Thread.ResetEvent = .{},
    finished: std.atomic.Value(u32) = std.atomic.Value(u32).init(0),

    fn destroy(_: ?*anyopaque) callconv(.c) void {
        _ = detached.finished.fetchAdd(1, .release);
    }

    fn run(_: ?*anyopaque) callconv(.c) ?*anyopaque {
        success(threads.bionic_pthread_setspecific(detached.key, &detached));
        detached.gate.wait();
        return null;
    }
};
var detached = Detached{};

test "creation and explicit detach both run TLS destructors without join handles" {
    success(threads.bionic_pthread_key_create(&detached.key, Detached.destroy));
    defer success(threads.bionic_pthread_key_delete(detached.key));
    var attr = threads.Attributes{};
    success(threads.bionic_pthread_attr_setdetachstate(&attr, 1));
    var first: threads.Thread = undefined;
    var second: threads.Thread = undefined;
    success(threads.bionic_pthread_create(&first, &attr, Detached.run, null));
    success(threads.bionic_pthread_create(&second, null, Detached.run, null));
    success(threads.bionic_pthread_detach(second));
    try equal(c.EINVAL, threads.bionic_pthread_join(first, null));
    try equal(c.EINVAL, threads.bionic_pthread_join(second, null));
    detached.gate.set();
    while (detached.finished.load(.acquire) != 2) std.Thread.yield() catch {};
}
