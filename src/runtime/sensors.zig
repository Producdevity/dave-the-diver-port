const std = @import("std");
const looper = @import("looper");
const c = @cImport({
    @cInclude("sys/eventfd.h");
    @cInclude("poll.h");
    @cInclude("unistd.h");
});

const Manager = struct { token: u8 = 0 };
const Sensor = opaque {};
const Queue = struct { loop: *looper.Looper, fd: c_int };
var manager: Manager = .{};
var count_sensors: ?*const fn () callconv(.c) c_int = null;
const allocator = std.heap.c_allocator;

pub fn configure(count: *const fn () callconv(.c) c_int) void {
    count_sensors = count;
}

pub fn ASensorManager_getInstance() callconv(.c) ?*Manager {
    const count = if (count_sensors) |query| query() else -1;
    if (count != 0) {
        std.debug.print("Sensor adapter requires verified empty firmware inventory; count={d}\n", .{count});
        std.os.linux.exit_group(90);
    }
    return &manager;
}

pub fn ASensorManager_getSensorList(self: ?*Manager, list: ?*?[*]const *const Sensor) callconv(.c) c_int {
    if (self != &manager) return -22;
    if (list) |output| output.* = null;
    return 0;
}

pub fn ASensorManager_getDefaultSensor(self: ?*Manager, kind: c_int) callconv(.c) ?*const Sensor {
    _ = self;
    _ = kind;
    return null;
}

pub fn ASensorManager_createEventQueue(self: ?*Manager, loop: ?*looper.Looper, ident: c_int, callback: ?looper.Callback, data: ?*anyopaque) callconv(.c) ?*Queue {
    if (self != &manager) return null;
    const owner = loop orelse return null;
    const fd = c.eventfd(0, c.EFD_CLOEXEC | c.EFD_NONBLOCK);
    if (fd < 0) return null;
    const queue = allocator.create(Queue) catch {
        _ = c.close(fd);
        return null;
    };
    if (looper.ALooper_addFd(owner, fd, ident, looper.input, callback, data) != 1) {
        _ = c.close(fd);
        allocator.destroy(queue);
        return null;
    }
    looper.ALooper_acquire(owner);
    queue.* = .{ .loop = owner, .fd = fd };
    return queue;
}

pub fn ASensorManager_destroyEventQueue(self: ?*Manager, queue: ?*Queue) callconv(.c) c_int {
    if (self != &manager) return -22;
    const item = queue orelse return -22;
    _ = looper.ALooper_removeFd(item.loop, item.fd);
    _ = c.close(item.fd);
    looper.ALooper_release(item.loop);
    allocator.destroy(item);
    return 0;
}

pub fn ASensorEventQueue_hasEvents(queue: ?*Queue) callconv(.c) c_int {
    const item = queue orelse return -22;
    var fd: c.struct_pollfd = .{ .fd = item.fd, .events = c.POLLIN, .revents = 0 };
    const result = c.poll(&fd, 1, 0);
    if (result < 0) return -@as(c_int, @intFromEnum(std.posix.errno(result)));
    if (fd.revents & (c.POLLERR | c.POLLHUP | c.POLLNVAL) != 0) return -1;
    return if (fd.revents & c.POLLIN != 0) 1 else 0;
}

pub fn ASensorEventQueue_getEvents(queue: ?*Queue, events: ?*anyopaque, count: usize) callconv(.c) isize {
    if (queue == null or (events == null and count != 0)) return -22;
    return if (count == 0) 0 else -11;
}

pub fn ASensorEventQueue_enableSensor(_: ?*Queue, _: ?*const Sensor) callconv(.c) c_int {
    return -22;
}
pub fn ASensorEventQueue_disableSensor(_: ?*Queue, _: ?*const Sensor) callconv(.c) c_int {
    return -22;
}
pub fn ASensorEventQueue_setEventRate(_: ?*Queue, _: ?*const Sensor, _: i32) callconv(.c) c_int {
    return -22;
}

pub fn lookup(name: []const u8) ?usize {
    inline for (comptime std.meta.declarations(@This())) |decl| {
        if (comptime std.mem.startsWith(u8, decl.name, "ASensor")) {
            if (std.mem.eql(u8, name, decl.name)) return @intFromPtr(&@field(@This(), decl.name));
        }
    }
    return null;
}
