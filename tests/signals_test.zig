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
var handler_stack_address = std.atomic.Value(usize).init(0);

fn alternateHandler(_: c_int) callconv(.c) void {
    var local: u8 = 0;
    handler_stack_address.store(@intFromPtr(&local), .monotonic);
}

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

test "alternate signal stack is queried and used by SA_ONSTACK handlers" {
    const memory = try std.heap.page_allocator.alloc(u8, 64 * 1024);
    defer std.heap.page_allocator.free(memory);
    const stack = signals.Stack{ .ss_sp = memory.ptr, .ss_flags = 0, .ss_size = memory.len };
    var previous_stack: signals.Stack = undefined;
    try equal(@as(c_int, 0), signals.bionic_sigaltstack(&stack, &previous_stack));
    defer _ = signals.bionic_sigaltstack(&previous_stack, null);
    var guarded: extern struct { before: u64 = 0x12345678, stack: signals.Stack = undefined, after: u64 = 0x87654321 } = .{};
    try equal(@as(c_int, 0), signals.bionic_sigaltstack(null, &guarded.stack));
    try equal(stack.ss_sp, guarded.stack.ss_sp);
    try equal(stack.ss_size, guarded.stack.ss_size);
    try equal(@as(c_int, 0), guarded.stack.ss_flags);
    try equal(@as(u64, 0x12345678), guarded.before);
    try equal(@as(u64, 0x87654321), guarded.after);
    const action = signals.Action{ .handler = @intFromPtr(&alternateHandler), .flags = c.SA_ONSTACK };
    var previous_action: signals.Action = undefined;
    try equal(@as(c_int, 0), signals.bionic_sigaction(c.SIGUSR1, &action, &previous_action));
    defer _ = signals.bionic_sigaction(c.SIGUSR1, &previous_action, null);
    handler_stack_address.store(0, .monotonic);
    try equal(@as(c_int, 0), c.raise(c.SIGUSR1));
    const address = handler_stack_address.load(.monotonic);
    try expect(address >= @intFromPtr(memory.ptr) and address < @intFromPtr(memory.ptr) + memory.len);
}

test "alternate stack rejects invalid flags and undersized storage" {
    var current: signals.Stack = undefined;
    try equal(@as(c_int, 0), signals.bionic_sigaltstack(null, &current));
    var byte: u8 = 0;
    var invalid = signals.Stack{ .ss_sp = &byte, .ss_flags = 8, .ss_size = 1 };
    var old = signals.Stack{ .ss_sp = &byte, .ss_flags = 123, .ss_size = 456 };
    try equal(@as(c_int, -1), signals.bionic_sigaltstack(&invalid, &old));
    try equal(@as(c_int, c.EINVAL), std.c._errno().*);
    try equal(@as(c_int, 123), old.ss_flags);
    try equal(@as(usize, 456), old.ss_size);
    invalid.ss_flags = 0;
    try equal(@as(c_int, -1), signals.bionic_sigaltstack(&invalid, null));
    try equal(@as(c_int, c.ENOMEM), std.c._errno().*);
    var after: signals.Stack = undefined;
    try equal(@as(c_int, 0), signals.bionic_sigaltstack(null, &after));
    try equal(current.ss_sp, after.ss_sp);
    try equal(current.ss_flags, after.ss_flags);
    try equal(current.ss_size, after.ss_size);
}
