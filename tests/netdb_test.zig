const std = @import("std");
const netdb = @import("netdb");
const equal = std.testing.expectEqual;

test "numeric IPv4 and IPv6 results own Android ordered fields" {
    inline for (.{ "127.0.0.1", "::1" }, .{ 2, 10 }, .{ 16, 28 }) |name, family, size| {
        const hints: netdb.AddrInfo = .{ .flags = 4 | 8 | 2, .family = family, .socktype = 1 };
        var result: ?*netdb.AddrInfo = null;
        try equal(0, netdb.bionic_getaddrinfo(name, "32123", &hints, &result));
        defer netdb.bionic_freeaddrinfo(result);
        const entry = result orelse return error.MissingResult;
        try equal(family, entry.family);
        try equal(size, entry.addrlen);
        try equal(1, entry.socktype);
        try equal(6, entry.protocol);
        try std.testing.expectEqualStrings(name, std.mem.span(entry.canonname.?));
        var host: [64]u8 = @splat(0xa5);
        var service: [16]u8 = @splat(0xa5);
        try equal(0, netdb.bionic_getnameinfo(entry.addr.?, entry.addrlen, &host, host.len, &service, service.len, 2 | 8));
        try std.testing.expectEqualStrings(name, std.mem.sliceTo(&host, 0));
        try std.testing.expectEqualStrings("32123", std.mem.sliceTo(&service, 0));
        try equal(0xa5, host[name.len + 1]);
        try equal(0xa5, service[6]);
        try equal(if (family == 2) 6 else 14, netdb.bionic_getnameinfo(entry.addr.?, entry.addrlen, &host, 1, null, 0, 2 | 8));
        try equal(0, netdb.bionic_getnameinfo(entry.addr.?, entry.addrlen, &host, host.len, null, 0, 32 | 2));
        try equal(8, netdb.bionic_getnameinfo(entry.addr.?, entry.addrlen, &host, host.len, null, 0, 2 | 4));
        host[0] = 0xa5;
        service[0] = 0xa5;
        try equal(0, netdb.bionic_getnameinfo(entry.addr.?, entry.addrlen, &host, 0x100000000, &service, 0x100000000, 2 | 8));
        try equal(0xa5, host[0]);
        try equal(0xa5, service[0]);
    }
}

test "Android hint flags and positive error codes are translated" {
    var hints: netdb.AddrInfo = .{ .flags = 4 | 8, .family = 2, .socktype = 1 };
    var result: ?*netdb.AddrInfo = null;
    try equal(8, netdb.bionic_getaddrinfo(null, null, null, &result));
    try equal(8, netdb.bionic_getaddrinfo("not-a-numeric-address", "123", &hints, &result));
    try equal(8, netdb.bionic_getaddrinfo("127.0.0.1", "http", &hints, &result));
    hints.flags = 0x800;
    try equal(3, netdb.bionic_getaddrinfo("127.0.0.1", null, &hints, &result));
    hints.flags = 0;
    hints.family = -1;
    try equal(5, netdb.bionic_getaddrinfo("127.0.0.1", null, &hints, &result));
    hints.family = 2;
    hints.addrlen = 1;
    try equal(12, netdb.bionic_getaddrinfo("127.0.0.1", null, &hints, &result));
    hints.addrlen = 0;
    hints.protocol = 17;
    try equal(12, netdb.bionic_getaddrinfo("127.0.0.1", null, &hints, &result));
    try equal(null, result);
    netdb.bionic_freeaddrinfo(null);
}

test "linked results and successive calls retain independent storage" {
    var first: ?*netdb.AddrInfo = null;
    var second: ?*netdb.AddrInfo = null;
    try equal(0, netdb.bionic_getaddrinfo("127.0.0.1", "456", null, &first));
    defer netdb.bionic_freeaddrinfo(first);
    try equal(0, netdb.bionic_getaddrinfo("127.0.0.2", "789", null, &second));
    defer netdb.bionic_freeaddrinfo(second);
    try std.testing.expect(first.? != second.?);
    var count: usize = 0;
    var cursor = first;
    while (cursor) |entry| : (cursor = entry.next) {
        count += 1;
        try std.testing.expect(count <= 16);
        var host: [64]u8 = undefined;
        var service: [16]u8 = undefined;
        try equal(0, netdb.bionic_getnameinfo(entry.addr.?, entry.addrlen, &host, host.len, &service, service.len, 2 | 8));
        try std.testing.expectEqualStrings("127.0.0.1", std.mem.sliceTo(&host, 0));
        try std.testing.expectEqualStrings("456", std.mem.sliceTo(&service, 0));
    }
    try std.testing.expect(count > 1);
}

test "reverse lookup validates families and preserves Android output ordering" {
    var address: [128]u8 align(8) = @splat(0);
    address[0] = 2;
    address[2] = 0x12;
    address[3] = 0x34;
    address[4] = 224;
    var host: [32]u8 = @splat(0xa5);
    var service: [16]u8 = @splat(0xa5);
    try equal(8, netdb.bionic_getnameinfo(&address, 16, &host, host.len, &service, service.len, 4 | 8));
    try std.testing.expectEqualStrings("4660", std.mem.sliceTo(&service, 0));
    try equal(0xa5, host[0]);
    try equal(6, netdb.bionic_getnameinfo(&address, 16, null, 0, &service, 1, 8));
    try equal(5, netdb.bionic_getnameinfo(&address, 15, null, 0, null, 0, 0));
    try equal(0, netdb.bionic_getnameinfo(&address, 16, null, 0, null, 0, 0));
    address[0] = 10;
    try equal(8, netdb.bionic_getnameinfo(&address, 28, &host, host.len, null, 0, 4));
    address[0] = 1;
    @memcpy(address[2..8], "local\x00");
    try equal(0, netdb.bionic_getnameinfo(&address, 8, &host, 4, &service, service.len, -1));
    try std.testing.expectEqualStrings("loc", std.mem.sliceTo(&host, 0));
    try equal(0, service[0]);
    address[0] = 99;
    try equal(5, netdb.bionic_getnameinfo(&address, address.len, &host, host.len, null, 0, 0));
}
