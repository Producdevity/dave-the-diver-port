const std = @import("std");
const socket = @import("socket");
const c = @cImport({
    @cInclude("sys/socket.h");
    @cInclude("poll.h");
    @cInclude("unistd.h");
    @cInclude("errno.h");
    @cInclude("sys/wait.h");
    @cInclude("signal.h");
});
fn function(comptime T: type, name: []const u8) T {
    return @ptrFromInt(socket.lookup(name) orelse @panic("missing socket import"));
}

test "socket resolver preserves data, readiness, EOF and errors" {
    var pair: [2]c_int = undefined;
    try std.testing.expectEqual(0, c.socketpair(c.AF_UNIX, c.SOCK_STREAM, 0, &pair));
    defer _ = c.close(pair[0]);
    defer _ = c.close(pair[1]);
    const send = function(*const fn (c_int, [*]const u8, usize, c_int) callconv(.c) isize, "send");
    const recv = function(*const fn (c_int, [*]u8, usize, c_int) callconv(.c) isize, "recv");
    const poll = function(*const fn ([*]c.struct_pollfd, c_uint, c_int) callconv(.c) c_int, "poll");
    const shutdown = function(*const fn (c_int, c_int) callconv(.c) c_int, "shutdown");
    var ready = [_]c.struct_pollfd{.{ .fd = pair[1], .events = c.POLLIN, .revents = 0 }};
    try std.testing.expectEqual(0, poll(&ready, 1, 0));
    try std.testing.expectEqual(5, send(pair[0], "hello", 5, c.MSG_NOSIGNAL));
    try std.testing.expectEqual(1, poll(&ready, 1, 1000));
    try std.testing.expect(ready[0].revents & c.POLLIN != 0);
    var data: [8]u8 = @splat(0xa5);
    try std.testing.expectEqual(5, recv(pair[1], &data, data.len, c.MSG_DONTWAIT));
    try std.testing.expectEqualStrings("hello", data[0..5]);
    try std.testing.expectEqualSlices(u8, &.{ 0xa5, 0xa5, 0xa5 }, data[5..]);
    try std.testing.expectEqual(-1, recv(pair[1], &data, data.len, c.MSG_DONTWAIT));
    try std.testing.expectEqual(c.EAGAIN, std.c._errno().*);
    try std.testing.expectEqual(0, shutdown(pair[0], c.SHUT_WR));
    try std.testing.expectEqual(1, poll(&ready, 1, 1000));
    try std.testing.expectEqual(0, recv(pair[1], &data, data.len, c.MSG_DONTWAIT));
    try std.testing.expectEqual(-1, send(-1, "x", 1, c.MSG_NOSIGNAL));
    try std.testing.expectEqual(c.EBADF, std.c._errno().*);
}

test "resolver does not forward incompatible resolver structures" {
    try std.testing.expect(socket.lookup("getaddrinfo") == null);
    try std.testing.expect(socket.lookup("gethostbyname") == null);
    try std.testing.expect(socket.lookup("ioctl") == null);
}

test "fortified fd sets preserve neighboring bits and reject invalid accesses" {
    var set: socket.FdSet = @splat(0);
    for (0..1024) |fd| {
        socket.bionic___FD_SET_chk(@intCast(fd), &set, @sizeOf(socket.FdSet));
        try std.testing.expectEqual(1, socket.bionic___FD_ISSET_chk(@intCast(fd), &set, @sizeOf(socket.FdSet)));
    }
    for (set) |word| try std.testing.expectEqual(std.math.maxInt(u64), word);
    for (0..1024) |fd| {
        socket.bionic___FD_CLR_chk(@intCast(fd), &set, @sizeOf(socket.FdSet));
        try std.testing.expectEqual(0, socket.bionic___FD_ISSET_chk(@intCast(fd), &set, @sizeOf(socket.FdSet)));
    }
    for (set) |word| try std.testing.expectEqual(0, word);
    for (0..3) |operation| {
        for ([_]c_int{ -1, 1024, 0 }, [_]usize{ 128, 128, 127 }) |fd, size| {
            const child = c.fork();
            if (child == 0) {
                switch (operation) {
                    0 => socket.bionic___FD_SET_chk(fd, &set, size),
                    1 => socket.bionic___FD_CLR_chk(fd, &set, size),
                    else => _ = socket.bionic___FD_ISSET_chk(fd, &set, size),
                }
                c._exit(99);
            }
            try std.testing.expect(child > 0);
            var status: c_int = 0;
            try std.testing.expectEqual(child, c.waitpid(child, &status, 0));
            try std.testing.expectEqual(c.SIGABRT, status & 0x7f);
        }
    }
}
