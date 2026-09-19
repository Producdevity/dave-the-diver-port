const std = @import("std");
const signals = @import("signals");
const c = @cImport({
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("signal.h");
    @cInclude("pthread.h");
    @cInclude("errno.h");
});
const equal = std.testing.expectEqual;
const expect = std.testing.expect;
var received = std.atomic.Value(c_int).init(0);

fn handler(signal: c_int) callconv(.c) void {
    received.store(signal, .monotonic);
}

fn infoHandler(signal: c_int, info: *const c.siginfo_t, context: ?*anyopaque) callconv(.c) void {
    received.store(if (info.si_signo == signal and context != null) signal else -1, .monotonic);
}

test "Android action layout and signal set boundaries" {
    try equal(@as(usize, 32), @sizeOf(signals.Action));
    try equal(@as(usize, 8), @offsetOf(signals.Action, "handler"));
    try equal(@as(usize, 16), @offsetOf(signals.Action, "mask"));
    var set: signals.Set = undefined;
    try equal(@as(c_int, 0), signals.bionic_sigemptyset(&set));
    for (1..65) |signal| {
        try equal(@as(c_int, 0), signals.bionic_sigaddset(&set, @intCast(signal)));
        try equal(@as(c_int, 1), signals.bionic_sigismember(&set, @intCast(signal)));
    }
    try equal(std.math.maxInt(signals.Set), set);
    for (1..65) |signal| try equal(@as(c_int, 0), signals.bionic_sigdelset(&set, @intCast(signal)));
    try equal(@as(signals.Set, 0), set);
    try equal(@as(c_int, 0), signals.bionic_sigfillset(&set));
    try equal(std.math.maxInt(signals.Set), set);
    for ([_]c_int{ -1, 0, 65 }) |invalid| {
        try equal(@as(c_int, -1), signals.bionic_sigaddset(&set, invalid));
        try equal(@as(c_int, c.EINVAL), std.c._errno().*);
        try equal(std.math.maxInt(signals.Set), set);
    }
}

test "action translation preserves masks and adjacent memory" {
    const action = signals.Action{ .handler = @intFromPtr(&handler), .flags = c.SA_RESTART, .mask = 1 << (c.SIGUSR2 - 1) };
    var previous: signals.Action = undefined;
    try equal(@as(c_int, 0), signals.bionic_sigaction(c.SIGUSR1, &action, &previous));
    defer _ = signals.bionic_sigaction(c.SIGUSR1, &previous, null);
    var guarded: extern struct { before: u64 = 0x12345678, action: signals.Action = .{}, after: u64 = 0x87654321 } = .{};
    try equal(@as(c_int, 0), signals.bionic_sigaction(c.SIGUSR1, null, &guarded.action));
    try equal(action.handler, guarded.action.handler);
    try equal(action.mask, guarded.action.mask);
    try expect(guarded.action.flags & c.SA_RESTART != 0);
    try equal(@as(u64, 0x12345678), guarded.before);
    try equal(@as(u64, 0x87654321), guarded.after);
    received.store(0, .monotonic);
    try equal(@as(c_int, 0), c.raise(c.SIGUSR1));
    try equal(@as(c_int, c.SIGUSR1), received.load(.monotonic));
}

test "SA_SIGINFO receives the signal and native context" {
    const action = signals.Action{ .handler = @intFromPtr(&infoHandler), .flags = c.SA_SIGINFO };
    var previous: signals.Action = undefined;
    try equal(@as(c_int, 0), signals.bionic_sigaction(c.SIGUSR1, &action, &previous));
    defer _ = signals.bionic_sigaction(c.SIGUSR1, &previous, null);
    received.store(0, .monotonic);
    try equal(@as(c_int, 0), c.raise(c.SIGUSR1));
    try equal(@as(c_int, c.SIGUSR1), received.load(.monotonic));
}

test "signal installs a handler and preserves the ignore sentinel" {
    var previous: signals.Action = undefined;
    try equal(@as(c_int, 0), signals.bionic_sigaction(c.SIGUSR1, null, &previous));
    defer _ = signals.bionic_sigaction(c.SIGUSR1, &previous, null);
    try equal(previous.handler, signals.bionic_signal(c.SIGUSR1, @intFromPtr(&handler)));
    received.store(0, .monotonic);
    try equal(@as(c_int, 0), c.raise(c.SIGUSR1));
    try equal(@as(c_int, c.SIGUSR1), received.load(.monotonic));
    try equal(@intFromPtr(&handler), signals.bionic_signal(c.SIGUSR1, 1));
    received.store(0, .monotonic);
    try equal(@as(c_int, 0), c.raise(c.SIGUSR1));
    try equal(@as(c_int, 0), received.load(.monotonic));
    try equal(@as(usize, 1), signals.bionic_signal(c.SIGUSR1, @intFromPtr(&handler)));
    const ignore = signals.Action{ .handler = 1 };
    var current: signals.Action = undefined;
    try equal(@as(c_int, 0), signals.bionic_sigaction(c.SIGUSR1, &ignore, null));
    try equal(@as(c_int, 0), signals.bionic_sigaction(c.SIGUSR1, null, &current));
    try equal(@as(usize, 1), current.handler);
}

test "blocked signals remain pending until the mask is restored" {
    const action = signals.Action{ .handler = @intFromPtr(&handler) };
    var previous: signals.Action = undefined;
    try equal(@as(c_int, 0), signals.bionic_sigaction(c.SIGUSR1, &action, &previous));
    defer _ = signals.bionic_sigaction(c.SIGUSR1, &previous, null);
    const block: signals.Set = 1 << (c.SIGUSR1 - 1);
    var old: signals.Set = undefined;
    try equal(@as(c_int, 0), signals.bionic_sigprocmask(c.SIG_BLOCK, &block, &old));
    defer _ = signals.bionic_sigprocmask(c.SIG_SETMASK, &old, null);
    received.store(0, .monotonic);
    try equal(@as(c_int, 0), c.raise(c.SIGUSR1));
    try equal(@as(c_int, 0), received.load(.monotonic));
    var pending: signals.Set = 0;
    try equal(@as(c_int, 0), signals.bionic_sigpending(&pending));
    try expect(pending & block != 0);
    try equal(@as(c_int, 0), signals.bionic_sigprocmask(c.SIG_SETMASK, &old, null));
    try equal(@as(c_int, c.SIGUSR1), received.load(.monotonic));
}

test "sigsuspend atomically unblocks and restores the calling thread mask" {
    const action = signals.Action{ .handler = @intFromPtr(&handler) };
    var previous: signals.Action = undefined;
    try equal(@as(c_int, 0), signals.bionic_sigaction(c.SIGUSR1, &action, &previous));
    defer _ = signals.bionic_sigaction(c.SIGUSR1, &previous, null);
    const block: signals.Set = 1 << (c.SIGUSR1 - 1);
    var old: signals.Set = undefined;
    try equal(@as(c_int, 0), signals.bionic_pthread_sigmask(c.SIG_BLOCK, &block, &old));
    defer _ = signals.bionic_pthread_sigmask(c.SIG_SETMASK, &old, null);
    received.store(0, .monotonic);
    const Sender = struct {
        fn run(thread: c.pthread_t) void {
            std.Thread.sleep(2 * std.time.ns_per_ms);
            std.debug.assert(c.pthread_kill(thread, c.SIGUSR1) == 0);
        }
    };
    const sender = try std.Thread.spawn(.{}, Sender.run, .{c.pthread_self()});
    defer sender.join();
    const temporary = old & ~block;
    try equal(@as(c_int, -1), signals.bionic_sigsuspend(&temporary));
    try equal(@as(c_int, c.EINTR), std.c._errno().*);
    try equal(@as(c_int, c.SIGUSR1), received.load(.monotonic));
    var current: signals.Set = 0;
    try equal(@as(c_int, 0), signals.bionic_pthread_sigmask(c.SIG_SETMASK, null, &current));
    try equal(old | block, current);
}

test "signal and sigprocmask report errors without overwriting output" {
    try equal(std.math.maxInt(usize), signals.bionic_signal(65, @intFromPtr(&handler)));
    try equal(@as(c_int, c.EINVAL), std.c._errno().*);
    const set: signals.Set = 0;
    var old: signals.Set = 0x12345678;
    try equal(@as(c_int, -1), signals.bionic_sigprocmask(-1, &set, &old));
    try equal(@as(c_int, c.EINVAL), std.c._errno().*);
    try equal(@as(signals.Set, 0x12345678), old);
    try equal(@as(c_int, c.EINVAL), signals.bionic_pthread_sigmask(-1, &set, &old));
    try equal(@as(signals.Set, 0x12345678), old);
}
