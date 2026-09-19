const std = @import("std");
const sync = @import("sync");
const c = @cImport({
    @cInclude("time.h");
    @cInclude("errno.h");
});
const expect = std.testing.expect;
const equal = std.testing.expectEqual;

fn success(result: c_int) void {
    std.debug.assert(result == 0);
}

test "Android synchronization layouts retain four-byte alignment" {
    try equal(@as(usize, 40), @sizeOf(sync.Mutex));
    try equal(@as(usize, 48), @sizeOf(sync.Condition));
    try equal(@as(usize, 56), @sizeOf(sync.RwLock));
    var bytes: [44]u8 align(8) = @splat(0);
    const mutex: *sync.Mutex = @ptrCast(@alignCast(&bytes[4]));
    success(sync.bionic_pthread_mutex_lock(mutex));
    success(sync.bionic_pthread_mutex_unlock(mutex));
    success(sync.bionic_pthread_mutex_destroy(mutex));
}

test "concurrent first use publishes one mutex" {
    const Counter = struct {
        mutex: sync.Mutex = .{},
        start: std.Thread.ResetEvent = .{},
        count: usize = 0,

        fn run(self: *@This()) void {
            self.start.wait();
            for (0..2000) |_| {
                success(sync.bionic_pthread_mutex_lock(&self.mutex));
                self.count += 1;
                success(sync.bionic_pthread_mutex_unlock(&self.mutex));
            }
        }
    };
    var counter = Counter{};
    var threads: [8]std.Thread = undefined;
    for (&threads) |*thread| thread.* = try std.Thread.spawn(.{}, Counter.run, .{&counter});
    counter.start.set();
    for (threads) |thread| thread.join();
    try equal(@as(usize, 16000), counter.count);
    try equal(@as(c_int, 0), sync.bionic_pthread_mutex_destroy(&counter.mutex));
    try equal(@as(c_int, c.EINVAL), sync.bionic_pthread_mutex_lock(&counter.mutex));
}

test "static recursive and error-checking mutexes preserve ownership" {
    var recursive = sync.Mutex{ .state = 0x4000 };
    success(sync.bionic_pthread_mutex_lock(&recursive));
    success(sync.bionic_pthread_mutex_trylock(&recursive));
    success(sync.bionic_pthread_mutex_unlock(&recursive));
    success(sync.bionic_pthread_mutex_unlock(&recursive));
    success(sync.bionic_pthread_mutex_destroy(&recursive));

    var checked = sync.Mutex{ .state = 0x8000 };
    success(sync.bionic_pthread_mutex_lock(&checked));
    try equal(@as(c_int, c.EDEADLK), sync.bionic_pthread_mutex_lock(&checked));
    try equal(@as(c_int, c.EBUSY), sync.bionic_pthread_mutex_trylock(&checked));
    try equal(@as(c_int, c.EBUSY), sync.bionic_pthread_mutex_destroy(&checked));
    const Other = struct {
        fn unlock(mutex: *sync.Mutex, result: *c_int) void {
            result.* = sync.bionic_pthread_mutex_unlock(mutex);
        }
    };
    var result: c_int = 0;
    const thread = try std.Thread.spawn(.{}, Other.unlock, .{ &checked, &result });
    thread.join();
    try equal(@as(c_int, c.EPERM), result);
    success(sync.bionic_pthread_mutex_unlock(&checked));
    success(sync.bionic_pthread_mutex_destroy(&checked));
}

fn deadline(clock: c_int, nanoseconds: i64) sync.Timespec {
    var now: c.struct_timespec = undefined;
    success(c.clock_gettime(clock, &now));
    const n = now.tv_nsec + nanoseconds;
    return .{ .tv_sec = now.tv_sec + @divTrunc(n, std.time.ns_per_s), .tv_nsec = @mod(n, std.time.ns_per_s) };
}

test "condition broadcast wakes waiters while preserving the mutex" {
    const Gate = struct {
        mutex: sync.Mutex = .{},
        condition: sync.Condition = .{},
        waiting: std.atomic.Value(u32) = std.atomic.Value(u32).init(0),
        open: bool = false,
        passed: u32 = 0,

        fn run(self: *@This()) void {
            success(sync.bionic_pthread_mutex_lock(&self.mutex));
            _ = self.waiting.fetchAdd(1, .release);
            const end = deadline(c.CLOCK_REALTIME, 3 * std.time.ns_per_s);
            while (!self.open) {
                if (sync.bionic_pthread_cond_timedwait(&self.condition, &self.mutex, &end) != 0) {
                    success(sync.bionic_pthread_mutex_unlock(&self.mutex));
                    return;
                }
            }
            self.passed += 1;
            success(sync.bionic_pthread_mutex_unlock(&self.mutex));
        }
    };
    var gate = Gate{};
    var threads: [4]std.Thread = undefined;
    for (&threads) |*thread| thread.* = try std.Thread.spawn(.{}, Gate.run, .{&gate});
    while (gate.waiting.load(.acquire) < threads.len) std.Thread.yield() catch {};
    success(sync.bionic_pthread_mutex_lock(&gate.mutex));
    gate.open = true;
    success(sync.bionic_pthread_cond_broadcast(&gate.condition));
    success(sync.bionic_pthread_mutex_unlock(&gate.mutex));
    for (threads) |thread| thread.join();
    try equal(@as(u32, threads.len), gate.passed);
    success(sync.bionic_pthread_cond_destroy(&gate.condition));
    success(sync.bionic_pthread_mutex_destroy(&gate.mutex));
}

test "condition attributes select monotonic deadlines" {
    var attr: i64 = undefined;
    success(sync.bionic_pthread_condattr_init(&attr));
    success(sync.bionic_pthread_condattr_setclock(&attr, 1));
    var condition: sync.Condition = undefined;
    success(sync.bionic_pthread_cond_init(&condition, &attr));
    success(sync.bionic_pthread_condattr_destroy(&attr));
    defer success(sync.bionic_pthread_cond_destroy(&condition));
    var mutex = sync.Mutex{};
    success(sync.bionic_pthread_mutex_lock(&mutex));
    const end = deadline(c.CLOCK_MONOTONIC, 20 * std.time.ns_per_ms);
    var timer = try std.time.Timer.start();
    try equal(@as(c_int, c.ETIMEDOUT), sync.bionic_pthread_cond_timedwait(&condition, &mutex, &end));
    try expect(timer.read() >= 10 * std.time.ns_per_ms);
    success(sync.bionic_pthread_mutex_unlock(&mutex));
    success(sync.bionic_pthread_mutex_destroy(&mutex));
}

test "mutex attributes and unsupported process sharing" {
    var attr: i64 = undefined;
    success(sync.bionic_pthread_mutexattr_init(&attr));
    try equal(@as(c_int, c.EINVAL), sync.bionic_pthread_mutexattr_settype(&attr, 3));
    success(sync.bionic_pthread_mutexattr_settype(&attr, 1));
    var mutex: sync.Mutex = undefined;
    success(sync.bionic_pthread_mutex_init(&mutex, &attr));
    success(sync.bionic_pthread_mutexattr_destroy(&attr));
    success(sync.bionic_pthread_mutex_lock(&mutex));
    success(sync.bionic_pthread_mutex_lock(&mutex));
    success(sync.bionic_pthread_mutex_unlock(&mutex));
    success(sync.bionic_pthread_mutex_unlock(&mutex));
    success(sync.bionic_pthread_mutex_destroy(&mutex));
    attr = 16;
    try equal(@as(c_int, c.ENOTSUP), sync.bionic_pthread_mutex_init(&mutex, &attr));
    var condition: sync.Condition = undefined;
    attr = 1;
    try equal(@as(c_int, c.ENOTSUP), sync.bionic_pthread_cond_init(&condition, &attr));
}

test "read-write locks serialize concurrent writers" {
    const Counter = struct {
        lock: sync.RwLock = .{},
        count: u32 = 0,
        fn run(self: *@This()) void {
            for (0..2000) |_| {
                success(sync.bionic_pthread_rwlock_wrlock(&self.lock));
                self.count += 1;
                success(sync.bionic_pthread_rwlock_unlock(&self.lock));
            }
        }
    };
    var counter = Counter{};
    const thread = try std.Thread.spawn(.{}, Counter.run, .{&counter});
    Counter.run(&counter);
    thread.join();
    success(sync.bionic_pthread_rwlock_rdlock(&counter.lock));
    try equal(@as(u32, 4000), counter.count);
    success(sync.bionic_pthread_rwlock_unlock(&counter.lock));
    success(sync.bionic_pthread_rwlock_destroy(&counter.lock));
}
