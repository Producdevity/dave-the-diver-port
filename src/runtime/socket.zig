const std = @import("std");
const c = @cImport({
    @cUndef("_FORTIFY_SOURCE");
    @cDefine("_FORTIFY_SOURCE", "0");
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("sys/socket.h");
    @cInclude("sys/select.h");
    @cInclude("poll.h");
    @cInclude("arpa/inet.h");
    @cInclude("net/if.h");
    @cInclude("stdlib.h");
});

comptime {
    if (@import("builtin").cpu.arch != .aarch64 or @import("builtin").os.tag != .linux)
        @compileError("Socket forwarding requires Linux AArch64");
    std.debug.assert(@sizeOf(c.socklen_t) == 4 and @sizeOf(c.sa_family_t) == 2);
    std.debug.assert(@sizeOf(c.struct_sockaddr) == 16 and @alignOf(c.struct_sockaddr) == 2);
    std.debug.assert(@sizeOf(c.struct_sockaddr_storage) == 128 and @alignOf(c.struct_sockaddr_storage) == 8);
    std.debug.assert(@sizeOf(c.struct_sockaddr_in) == 16 and @sizeOf(c.struct_sockaddr_in6) == 28);
    std.debug.assert(@offsetOf(c.struct_sockaddr_in, "sin_addr") == 4);
    std.debug.assert(@offsetOf(c.struct_sockaddr_in6, "sin6_addr") == 8);
    std.debug.assert(@offsetOf(c.struct_sockaddr_in6, "sin6_scope_id") == 24);
    std.debug.assert(@sizeOf(c.struct_iovec) == 16 and @alignOf(c.struct_iovec) == 8);
    std.debug.assert(@sizeOf(c.struct_msghdr) == 56 and @alignOf(c.struct_msghdr) == 8);
    for (.{ "msg_name", "msg_namelen", "msg_iov", "msg_iovlen", "msg_control", "msg_controllen", "msg_flags" }, .{ 0, 8, 16, 24, 32, 40, 48 }) |field, offset|
        std.debug.assert(@offsetOf(c.struct_msghdr, field) == offset);
    std.debug.assert(@sizeOf(c.struct_cmsghdr) == 16 and @alignOf(c.struct_cmsghdr) == 8);
    std.debug.assert(@sizeOf(c.struct_pollfd) == 8 and @alignOf(c.struct_pollfd) == 4);
    std.debug.assert(@offsetOf(c.struct_pollfd, "events") == 4 and @offsetOf(c.struct_pollfd, "revents") == 6);
    std.debug.assert(@sizeOf(c.nfds_t) == 8 and @sizeOf(c.fd_set) == 128 and @alignOf(c.fd_set) == 8);
    std.debug.assert(@sizeOf(c.struct_timeval) == 16 and @offsetOf(c.struct_timeval, "tv_usec") == 8);
    std.debug.assert(c.AF_UNIX == 1 and c.AF_INET == 2 and c.AF_INET6 == 10);
    std.debug.assert(c.SOCK_STREAM == 1 and c.SOCK_DGRAM == 2);
    std.debug.assert(c.SOCK_NONBLOCK == 0x800 and c.SOCK_CLOEXEC == 0x80000);
    std.debug.assert(c.SOL_SOCKET == 1 and c.SO_REUSEADDR == 2 and c.SO_ERROR == 4);
    std.debug.assert(c.MSG_PEEK == 2 and c.MSG_DONTWAIT == 0x40 and c.MSG_NOSIGNAL == 0x4000);
    std.debug.assert(c.SHUT_RD == 0 and c.SHUT_WR == 1 and c.SHUT_RDWR == 2);
    std.debug.assert(c.POLLIN == 1 and c.POLLOUT == 4 and c.POLLERR == 8 and c.POLLHUP == 16);
}

pub export fn bionic_poll(fds: [*c]c.struct_pollfd, count: c_uint, timeout_ms: c_int) c_int {
    // Android nfds_t is 32-bit even on AArch64; glibc uses unsigned long.
    return c.poll(fds, count, timeout_ms);
}

pub const FdSet = [16]u64;

fn checkedFd(fd: c_int, size: usize) usize {
    if (fd < 0 or fd >= 1024 or size < @sizeOf(FdSet)) {
        std.debug.print("FORTIFY: invalid fd_set access: fd={d}, size={d}\n", .{ fd, size });
        c.abort();
    }
    return @intCast(fd);
}

pub export fn bionic___FD_SET_chk(fd: c_int, set: *FdSet, size: usize) void {
    const index = checkedFd(fd, size);
    set[index / 64] |= @as(u64, 1) << @as(u6, @intCast(index % 64));
}

pub export fn bionic___FD_CLR_chk(fd: c_int, set: *FdSet, size: usize) void {
    const index = checkedFd(fd, size);
    set[index / 64] &= ~(@as(u64, 1) << @as(u6, @intCast(index % 64)));
}

pub export fn bionic___FD_ISSET_chk(fd: c_int, set: *const FdSet, size: usize) c_int {
    const index = checkedFd(fd, size);
    return @intFromBool(set[index / 64] & (@as(u64, 1) << @as(u6, @intCast(index % 64))) != 0);
}

pub fn lookup(name: []const u8) ?usize {
    if (std.mem.eql(u8, name, "poll")) return @intFromPtr(&bionic_poll);
    if (std.mem.eql(u8, name, "__FD_SET_chk")) return @intFromPtr(&bionic___FD_SET_chk);
    if (std.mem.eql(u8, name, "__FD_CLR_chk")) return @intFromPtr(&bionic___FD_CLR_chk);
    if (std.mem.eql(u8, name, "__FD_ISSET_chk")) return @intFromPtr(&bionic___FD_ISSET_chk);
    inline for (.{ "socket", "bind", "connect", "listen", "accept", "shutdown", "getsockname", "getpeername", "setsockopt", "getsockopt", "send", "recv", "recvfrom", "sendmsg", "recvmsg", "select", "inet_addr", "inet_pton", "inet_ntop", "if_nametoindex" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(c, symbol));
    }
    return null;
}
