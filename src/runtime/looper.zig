const std = @import("std");
const c = @cImport({
    @cInclude("pthread.h");
    @cInclude("sys/epoll.h");
    @cInclude("sys/eventfd.h");
    @cInclude("unistd.h");
    @cInclude("errno.h");
});

pub const wake = -1;
pub const callback = -2;
pub const timeout = -3;
pub const failure = -4;
pub const input = 1;
pub const output = 2;
pub const hangup = 8;
pub const Callback = *const fn (c_int, c_int, ?*anyopaque) callconv(.c) c_int;
const allocator = std.heap.c_allocator;

const Watch = struct {
    sequence: u64,
    fd: c_int,
    ident: c_int,
    function: ?Callback,
    data: ?*anyopaque,
};

const Response = struct { sequence: u64, events: c_int };

pub const Looper = struct {
    epoll_fd: c_int,
    wake_fd: c_int,
    references: std.atomic.Value(usize) = std.atomic.Value(usize).init(1),
    mutex: std.Thread.Mutex = .{},
    watches: std.ArrayListUnmanaged(Watch) = .{},
    next_sequence: u64 = 1,
    allow_identifiers: bool,
    responses: [16]Response = undefined,
    response_count: usize = 0,
    response_index: usize = 0,

    fn get(self: *Looper, sequence: u64) ?Watch {
        self.mutex.lock();
        defer self.mutex.unlock();
        for (self.watches.items) |watch| {
            if (watch.sequence == sequence) return watch;
        }
        return null;
    }

    fn remove(self: *Looper, fd: c_int, sequence: ?u64) c_int {
        self.mutex.lock();
        defer self.mutex.unlock();
        for (self.watches.items, 0..) |watch, index| {
            if (watch.fd != fd or (sequence != null and watch.sequence != sequence.?)) continue;
            _ = c.epoll_ctl(self.epoll_fd, c.EPOLL_CTL_DEL, fd, null);
            _ = self.watches.swapRemove(index);
            return 1;
        }
        return 0;
    }
};

var thread_key: c.pthread_key_t = undefined;
var key_once: c.pthread_once_t = c.PTHREAD_ONCE_INIT;
var key_valid = false;

fn releaseThread(value: ?*anyopaque) callconv(.c) void {
    ALooper_release(@ptrCast(@alignCast(value)));
}

fn createKey() callconv(.c) void {
    key_valid = c.pthread_key_create(&thread_key, releaseThread) == 0;
}

pub export fn ALooper_forThread() ?*Looper {
    if (c.pthread_once(&key_once, createKey) != 0 or !key_valid) return null;
    return @ptrCast(@alignCast(c.pthread_getspecific(thread_key)));
}

pub export fn ALooper_prepare(options: c_int) ?*Looper {
    if (ALooper_forThread()) |existing| return existing;
    if (!key_valid) return null;
    const epoll_fd = c.epoll_create1(c.EPOLL_CLOEXEC);
    if (epoll_fd < 0) return null;
    const wake_fd = c.eventfd(0, c.EFD_NONBLOCK | c.EFD_CLOEXEC);
    if (wake_fd < 0) {
        _ = c.close(epoll_fd);
        return null;
    }
    const self = allocator.create(Looper) catch {
        _ = c.close(wake_fd);
        _ = c.close(epoll_fd);
        return null;
    };
    self.* = .{ .epoll_fd = epoll_fd, .wake_fd = wake_fd, .allow_identifiers = options & 1 != 0 };
    var event = c.struct_epoll_event{ .events = c.EPOLLIN, .data = .{ .u64 = 0 } };
    if (c.epoll_ctl(epoll_fd, c.EPOLL_CTL_ADD, wake_fd, &event) != 0 or
        c.pthread_setspecific(thread_key, self) != 0)
    {
        ALooper_release(self);
        return null;
    }
    return self;
}

pub export fn ALooper_acquire(value: ?*Looper) void {
    const self = value orelse return;
    _ = self.references.fetchAdd(1, .monotonic);
}

pub export fn ALooper_release(value: ?*Looper) void {
    const self = value orelse return;
    if (self.references.fetchSub(1, .acq_rel) != 1) return;
    _ = c.close(self.epoll_fd);
    _ = c.close(self.wake_fd);
    self.watches.deinit(allocator);
    allocator.destroy(self);
}

pub export fn ALooper_wake(value: ?*Looper) void {
    const self = value orelse return;
    const one: u64 = 1;
    while (c.write(self.wake_fd, &one, @sizeOf(u64)) < 0) {
        if (c.__errno_location().* != c.EINTR) break;
    }
}

pub export fn ALooper_addFd(value: ?*Looper, fd: c_int, ident: c_int, events: c_int, function: ?Callback, data: ?*anyopaque) c_int {
    const self = value orelse return -1;
    if (fd < 0 or (function == null and (!self.allow_identifiers or ident < 0))) return -1;
    self.mutex.lock();
    defer self.mutex.unlock();
    var slot: ?usize = null;
    for (self.watches.items, 0..) |watch, index| {
        if (watch.fd == fd) {
            slot = index;
            break;
        }
    }
    if (slot == null) self.watches.ensureUnusedCapacity(allocator, 1) catch return -1;
    const sequence = self.next_sequence;
    self.next_sequence = std.math.add(u64, sequence, 1) catch return -1;
    var event = c.struct_epoll_event{ .events = 0, .data = .{ .u64 = sequence } };
    if (events & input != 0) event.events |= c.EPOLLIN;
    if (events & output != 0) event.events |= c.EPOLLOUT;
    const operation: c_int = if (slot == null) c.EPOLL_CTL_ADD else c.EPOLL_CTL_MOD;
    if (c.epoll_ctl(self.epoll_fd, operation, fd, &event) != 0) {
        if (operation != c.EPOLL_CTL_MOD or c.__errno_location().* != c.ENOENT or
            c.epoll_ctl(self.epoll_fd, c.EPOLL_CTL_ADD, fd, &event) != 0) return -1;
    }
    const watch = Watch{ .sequence = sequence, .fd = fd, .ident = ident, .function = function, .data = data };
    if (slot) |index| self.watches.items[index] = watch else self.watches.appendAssumeCapacity(watch);
    return 1;
}

pub export fn ALooper_removeFd(value: ?*Looper, fd: c_int) c_int {
    return if (value) |self| self.remove(fd, null) else -1;
}

pub export fn ALooper_pollOnce(milliseconds: c_int, out_fd: ?*c_int, out_events: ?*c_int, out_data: ?*?*anyopaque) c_int {
    if (out_fd) |fd| fd.* = 0;
    if (out_events) |events| events.* = 0;
    if (out_data) |data| data.* = null;
    const self = ALooper_forThread() orelse return failure;
    while (self.response_index < self.response_count) {
        const response = self.responses[self.response_index];
        self.response_index += 1;
        const watch = self.get(response.sequence) orelse continue;
        if (out_fd) |fd| fd.* = watch.fd;
        if (out_events) |events| events.* = response.events;
        if (out_data) |data| data.* = watch.data;
        return watch.ident;
    }
    self.response_count = 0;
    self.response_index = 0;
    var events: [16]c.struct_epoll_event = undefined;
    const count = c.epoll_wait(self.epoll_fd, &events, events.len, milliseconds);
    if (count < 0) return if (c.__errno_location().* == c.EINTR) wake else failure;
    if (count == 0) return timeout;
    var invoked = false;
    for (events[0..@intCast(count)]) |event| {
        if (event.data.u64 == 0) {
            var token: u64 = undefined;
            while (c.read(self.wake_fd, &token, @sizeOf(u64)) < 0) {
                if (c.__errno_location().* != c.EINTR) break;
            }
            continue;
        }
        const watch = self.get(event.data.u64) orelse continue;
        var flags: c_int = 0;
        if (event.events & c.EPOLLIN != 0) flags |= input;
        if (event.events & c.EPOLLOUT != 0) flags |= output;
        if (event.events & c.EPOLLERR != 0) flags |= 4;
        if (event.events & c.EPOLLHUP != 0) flags |= hangup;
        if (watch.function) |function| {
            invoked = true;
            // A callback may replace its registration before returning zero.
            if (function(watch.fd, flags, watch.data) == 0) _ = self.remove(watch.fd, watch.sequence);
        } else {
            self.responses[self.response_count] = .{ .sequence = watch.sequence, .events = flags };
            self.response_count += 1;
        }
    }
    if (invoked) return callback;
    if (self.response_count != 0) return ALooper_pollOnce(0, out_fd, out_events, out_data);
    return wake;
}

pub export fn ALooper_pollAll(milliseconds: c_int, out_fd: ?*c_int, out_events: ?*c_int, out_data: ?*?*anyopaque) c_int {
    var timer = std.time.Timer.start() catch return failure;
    var remaining = milliseconds;
    while (true) {
        const result = ALooper_pollOnce(remaining, out_fd, out_events, out_data);
        if (result != callback) return result;
        if (milliseconds >= 0) {
            const elapsed = timer.read() / std.time.ns_per_ms;
            remaining = if (elapsed >= milliseconds) 0 else milliseconds - @as(c_int, @intCast(elapsed));
        }
    }
}
