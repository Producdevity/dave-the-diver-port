const std = @import("std");
const sem = @import("semaphore");
const c = @cImport({
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("errno.h");
    @cInclude("time.h");
    @cInclude("unistd.h");
    @cInclude("sys/mman.h");
    @cInclude("sys/wait.h");
    @cInclude("sys/time.h");
    @cInclude("signal.h");
});
const equal = std.testing.expectEqual;
fn success(result: c_int) void {
    std.debug.assert(result == 0);
}
fn deadline() sem.Timespec {
    var result: sem.Timespec = undefined;
    success(c.clock_gettime(c.CLOCK_REALTIME, @ptrCast(&result)));
    result.tv_sec += 3;
    return result;
}

var signalled: sem.Semaphore = undefined;
fn postSignal(_: c_int) callconv(.c) void {
    _ = sem.bionic_sem_post(&signalled);
}
fn interruptSignal(_: c_int) callconv(.c) void {}

test "signal handler can post and an interrupted wait reports EINTR" {
    try equal(0, sem.bionic_sem_init(&signalled, 0, 0));
    defer success(sem.bionic_sem_destroy(&signalled));
    var action = std.mem.zeroes(c.struct_sigaction);
    action.__sigaction_handler.sa_handler = interruptSignal;
    var previous: c.struct_sigaction = undefined;
    try equal(0, c.sigaction(c.SIGALRM, &action, &previous));
    defer success(c.sigaction(c.SIGALRM, &previous, null));
    var timer = std.mem.zeroes(c.struct_itimerval);
    timer.it_value.tv_usec = 20000;
    timer.it_interval.tv_usec = 20000;
    var old: c.struct_itimerval = undefined;
    try equal(0, c.setitimer(c.ITIMER_REAL, &timer, &old));
    defer success(c.setitimer(c.ITIMER_REAL, &old, null));
    const end = deadline();
    try equal(-1, sem.bionic_sem_timedwait(&signalled, &end));
    try equal(c.EINTR, std.c._errno().*);
    const disabled = std.mem.zeroes(c.struct_itimerval);
    try equal(0, c.setitimer(c.ITIMER_REAL, &disabled, null));
    action.__sigaction_handler.sa_handler = postSignal;
    try equal(0, c.sigaction(c.SIGALRM, &action, null));
    try equal(0, c.raise(c.SIGALRM));
    try equal(0, sem.bionic_sem_trywait(&signalled));
}

test "four-byte aligned Android storage preserves canaries and count bounds" {
    var storage: [24]u8 align(8) = @splat(0xa5);
    const value: *sem.Semaphore = @ptrCast(@alignCast(&storage[4]));
    try equal(0, sem.bionic_sem_init(value, 0, sem.maximum));
    try equal(-1, sem.bionic_sem_post(value));
    try equal(c.EOVERFLOW, std.c._errno().*);
    var count: c_int = -1;
    try equal(0, sem.bionic_sem_getvalue(value, &count));
    try equal(sem.maximum, @as(u32, @intCast(count)));
    try equal(0, sem.bionic_sem_trywait(value));
    try equal(0, sem.bionic_sem_post(value));
    try equal(0, sem.bionic_sem_destroy(value));
    try equal(-1, sem.bionic_sem_init(value, 0, sem.maximum + 1));
    try equal(c.EINVAL, std.c._errno().*);
    for (storage[0..4]) |byte| try equal(0xa5, byte);
    for (storage[20..]) |byte| try equal(0xa5, byte);
}

test "timeouts validate only after trying an available token" {
    var value: sem.Semaphore = undefined;
    try equal(0, sem.bionic_sem_init(&value, 0, 1));
    defer success(sem.bionic_sem_destroy(&value));
    const invalid = sem.Timespec{ .tv_sec = 0, .tv_nsec = 1000000000 };
    try equal(0, sem.bionic_sem_timedwait(&value, &invalid));
    try equal(-1, sem.bionic_sem_timedwait(&value, &invalid));
    try equal(c.EINVAL, std.c._errno().*);
    const expired = sem.Timespec{ .tv_sec = 0, .tv_nsec = 0 };
    try equal(-1, sem.bionic_sem_timedwait(&value, &expired));
    try equal(c.ETIMEDOUT, std.c._errno().*);
    try equal(-1, sem.bionic_sem_trywait(&value));
    try equal(c.EAGAIN, std.c._errno().*);
    var count: c_int = -1;
    try equal(0, sem.bionic_sem_getvalue(&value, &count));
    try equal(0, count);
}

test "contended producers and consumers neither lose nor duplicate tokens" {
    const Queue = struct {
        semaphore: sem.Semaphore = undefined,
        consumed: std.atomic.Value(u32) = std.atomic.Value(u32).init(0),
        fn run(self: *@This()) void {
            for (0..1000) |_| {
                success(sem.bionic_sem_wait(&self.semaphore));
                _ = self.consumed.fetchAdd(1, .monotonic);
            }
        }
    };
    var queue = Queue{};
    try equal(0, sem.bionic_sem_init(&queue.semaphore, 0, 0));
    defer success(sem.bionic_sem_destroy(&queue.semaphore));
    var workers: [8]std.Thread = undefined;
    for (&workers) |*worker| worker.* = try std.Thread.spawn(.{}, Queue.run, .{&queue});
    for (0..8000) |_| success(sem.bionic_sem_post(&queue.semaphore));
    for (workers) |worker| worker.join();
    try equal(8000, queue.consumed.load(.acquire));
    try equal(-1, sem.bionic_sem_trywait(&queue.semaphore));
}

test "shared futex wakes a different process and publishes shared data" {
    const Shared = extern struct { ready: sem.Semaphore, done: sem.Semaphore, payload: u32 };
    const mapping = c.mmap(null, 4096, c.PROT_READ | c.PROT_WRITE, c.MAP_SHARED | c.MAP_ANONYMOUS, -1, 0);
    if (mapping == c.MAP_FAILED) return error.MapFailed;
    defer success(c.munmap(mapping, 4096));
    const shared: *Shared = @ptrCast(@alignCast(mapping.?));
    try equal(0, sem.bionic_sem_init(&shared.ready, 1, 0));
    try equal(0, sem.bionic_sem_init(&shared.done, 1, 0));
    defer success(sem.bionic_sem_destroy(&shared.ready));
    defer success(sem.bionic_sem_destroy(&shared.done));
    const child = c.fork();
    if (child < 0) return error.ForkFailed;
    if (child == 0) {
        const end = deadline();
        if (sem.bionic_sem_timedwait(&shared.ready, &end) != 0) c._exit(1);
        if (shared.payload != 42) c._exit(2);
        shared.payload = 84;
        if (sem.bionic_sem_post(&shared.done) != 0) c._exit(3);
        c._exit(0);
    }
    var status: c_int = -1;
    defer _ = c.waitpid(child, &status, 0);
    shared.payload = 42;
    try equal(0, sem.bionic_sem_post(&shared.ready));
    const end = deadline();
    try equal(0, sem.bionic_sem_timedwait(&shared.done, &end));
    try equal(84, shared.payload);
    try equal(child, c.waitpid(child, &status, 0));
    try equal(0, status);
}
