const std = @import("std");
const dl = @import("dlfcn");
const threads = @import("threads");
extern fn guest_tls_initialize() c_int;

fn slots() [*]usize {
    return @ptrFromInt(asm volatile ("mrs %[value], tpidr_el0"
        : [value] "=r" (-> usize),
    ));
}

fn initialize() callconv(.c) void {
    std.debug.assert(guest_tls_initialize() == 1);
}

fn missing(_: ?*anyopaque, _: [:0]const u8) ?usize {
    return null;
}

fn checkErrors() !usize {
    const guard = slots()[5];
    try std.testing.expect(guard != 0);
    for (0..100) |_| {
        try std.testing.expect(dl.bionic_dlopen("unregistered-guest-library.so", 2) == null);
        const message = dl.bionic_dlerror() orelse return error.MissingLoaderError;
        try std.testing.expect(std.mem.indexOf(u8, std.mem.span(message), "unregistered-guest-library.so") != null);
        try std.testing.expectEqual(guard, slots()[5]);
        try std.testing.expectEqual(@as(c_int, 1), guest_tls_initialize());
        try std.testing.expectEqual(guard, slots()[5]);
    }
    return @intFromPtr(slots());
}

const Worker = struct { thread_pointer: usize = 0, valid: bool = false };
fn work(raw: ?*anyopaque) callconv(.c) ?*anyopaque {
    const worker: *Worker = @ptrCast(@alignCast(raw.?));
    worker.thread_pointer = checkErrors() catch return null;
    worker.valid = true;
    return null;
}

test "Android stack guards survive loader errors on main and guest-created threads" {
    try std.testing.expectEqual(@as(c_int, 1), guest_tls_initialize());
    const set = try dl.libraries.Set.create(std.testing.allocator, .{ .lookup = missing }, &.{});
    try dl.bind(set);
    defer dl.shutdown(set) catch unreachable;
    const main_pointer = try checkErrors();
    threads.configureGuestTls(initialize);
    var workers: [8]Worker = @splat(.{});
    var handles: [8]threads.Thread = undefined;
    var created: usize = 0;
    defer for (handles[0..created]) |thread| {
        std.debug.assert(threads.bionic_pthread_join(thread, null) == 0);
    };
    for (&workers, &handles) |*worker, *thread| {
        try std.testing.expectEqual(@as(c_int, 0), threads.bionic_pthread_create(thread, null, work, worker));
        created += 1;
    }
    for (handles) |thread| try std.testing.expectEqual(@as(c_int, 0), threads.bionic_pthread_join(thread, null));
    created = 0;
    for (workers, 0..) |worker, index| {
        try std.testing.expect(worker.valid);
        try std.testing.expect(worker.thread_pointer != main_pointer);
        for (workers[0..index]) |previous| try std.testing.expect(previous.thread_pointer != worker.thread_pointer);
    }
}
