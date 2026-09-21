const std = @import("std");
const zlib = @import("zlib");
const equal = std.testing.expectEqual;
const raw = "\x0b\xc8\x2f\x2a\xf1\x4d\x2c\x2e\x49\x2d\x52\x48\xcb\x2c\xca\x2d\x4f\x2c\x4a\x55\xc8\xcc\x4b\xcb\x49\x2c\x49\xb5\x52\xc8\x2f\xca\x4c\xcf\xcc\x4b\xcc\x51\x48\xaa\x2c\x49\x2d\x56\x28\x2e\x49\xac\x04\x4a\x96\x24\x26\x97\xe8\x71\x05\x0c\x1d\x8d\x00";
const wrapped = "\x78\x9c" ++ raw ++ "\x4f\x8c\x55\x0d";
const gzip = "\x1f\x8b\x08\x00\x00\x00\x00\x00\x00\x13" ++ raw ++ "\x8b\x39\x79\xd0\xe4\x00\x00\x00";
const expected = "PortMaster firmware inflate: original bytes stay intact.\n" ** 4;

fn function(comptime T: type, name: []const u8) T {
    return @ptrFromInt(zlib.lookup(name) orelse @panic("firmware zlib unavailable"));
}
fn init(stream: ?*zlib.Stream, bits: c_int) c_int {
    return function(*const fn (?*zlib.Stream, c_int, ?[*:0]const u8, c_int) callconv(.c) c_int, "inflateInit2_")(stream, bits, "1.2.6", @sizeOf(zlib.Stream));
}
fn inflate(stream: ?*zlib.Stream, flush: c_int) c_int {
    return function(*const fn (?*zlib.Stream, c_int) callconv(.c) c_int, "inflate")(stream, flush);
}
fn end(stream: ?*zlib.Stream) c_int {
    return function(*const fn (?*zlib.Stream) callconv(.c) c_int, "inflateEnd")(stream);
}

test "firmware inflate handles fragmented raw, zlib and gzip streams" {
    try equal(null, zlib.lookup("not_a_zlib_function"));
    for ([_][]const u8{ raw, wrapped, gzip }, [_]c_int{ -15, 15, 31 }) |input, bits| {
        var stream: zlib.Stream = .{};
        try equal(0, init(&stream, bits));
        defer std.debug.assert(end(&stream) == 0);
        var output: [expected.len + 8]u8 = @splat(0xa5);
        var supplied: usize = 0;
        var result: c_int = 0;
        var iterations: usize = 0;
        while (result != 1 and iterations < 512) : (iterations += 1) {
            if (stream.avail_in == 0 and supplied < input.len) {
                stream.next_in = input.ptr + supplied;
                stream.avail_in = @intCast(@min(3, input.len - supplied));
                supplied += stream.avail_in;
            }
            stream.next_out = output[4..].ptr + stream.total_out;
            stream.avail_out = @intCast(@min(7, output.len - 4 - stream.total_out));
            result = inflate(&stream, 0);
            try std.testing.expect(result == 0 or result == 1);
        }
        try equal(1, result);
        try equal(input.len, stream.total_in);
        try equal(expected.len, stream.total_out);
        try std.testing.expectEqualStrings(expected, output[4 .. 4 + expected.len]);
        try std.testing.expect(std.mem.allEqual(u8, output[0..4], 0xa5));
        try std.testing.expect(std.mem.allEqual(u8, output[4 + expected.len ..], 0xa5));
    }
}

test "firmware inflate rejects ABI mismatch and corrupt data" {
    var stream: zlib.Stream = .{};
    const initialize = function(*const fn (?*zlib.Stream, c_int, ?[*:0]const u8, c_int) callconv(.c) c_int, "inflateInit2_");
    try equal(-6, initialize(&stream, 15, "2.0", @sizeOf(zlib.Stream)));
    try equal(-6, initialize(&stream, 15, "1.2.6", @sizeOf(zlib.Stream) - 8));
    try equal(-2, init(null, 15));
    try equal(-2, init(&stream, 7));
    try equal(0, init(&stream, 15));
    defer std.debug.assert(end(&stream) == 0);
    var corrupt = wrapped.*;
    corrupt[corrupt.len - 1] ^= 1;
    var output: [expected.len]u8 = undefined;
    stream.next_in = &corrupt;
    stream.avail_in = corrupt.len;
    stream.next_out = &output;
    stream.avail_out = output.len;
    try equal(-3, inflate(&stream, 4));
    try std.testing.expect(stream.msg != null);
}

test "firmware inflate calls guest allocators and reports allocation failure" {
    const c = @cImport(@cInclude("stdlib.h"));
    const Allocations = struct {
        allocations: usize = 0,
        frees: usize = 0,
        fail: bool = false,
        fn allocate(context: ?*anyopaque, count: c_uint, size: c_uint) callconv(.c) ?*anyopaque {
            const self: *@This() = @ptrCast(@alignCast(context.?));
            if (self.fail) return null;
            const memory = c.calloc(count, size);
            if (memory != null) self.allocations += 1;
            return memory;
        }
        fn free(context: ?*anyopaque, memory: ?*anyopaque) callconv(.c) void {
            const self: *@This() = @ptrCast(@alignCast(context.?));
            self.frees += 1;
            c.free(memory);
        }
    };
    var allocations: Allocations = .{};
    var stream: zlib.Stream = .{ .zalloc = Allocations.allocate, .zfree = Allocations.free, .@"opaque" = &allocations };
    try equal(0, init(&stream, -15));
    try std.testing.expect(allocations.allocations > 0);
    try equal(0, end(&stream));
    try equal(allocations.allocations, allocations.frees);
    allocations.fail = true;
    try equal(-4, init(&stream, -15));
    try equal(allocations.allocations, allocations.frees);
}
