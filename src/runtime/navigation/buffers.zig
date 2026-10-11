const std = @import("std");
const a = std.heap.c_allocator;
pub export fn dave_buffer_pack(data: [*]const u8, size: usize, result: *?[*]u8, length: *usize) bool {
    result.* = null;
    length.* = 0;
    if (size > 32 * 1024 * 1024) return false;
    var out = std.ArrayList(u8).init(a);
    defer out.deinit();
    var input = std.io.fixedBufferStream(data[0..size]);
    std.compress.zlib.compress(input.reader(), out.writer(), .{ .level = .fast }) catch return false;
    const owned = out.toOwnedSlice() catch return false;
    result.* = owned.ptr;
    length.* = owned.len;
    return true;
}
pub export fn dave_buffer_unpack(data: [*]const u8, size: usize, result: [*]u8, length: usize) bool {
    var input = std.io.fixedBufferStream(data[0..size]);
    var output = std.io.fixedBufferStream(result[0..length]);
    std.compress.zlib.decompress(input.reader(), output.writer()) catch return false;
    return output.pos == length and input.pos == size;
}
pub export fn dave_buffer_free(data: [*]u8, size: usize) void {
    a.free(data[0..size]);
}
test "buffer codec preserves bytes and rejects invalid output sizes and truncation" {
    var input: [65536]u8 = undefined;
    for (&input, 0..) |*v, i| v.* = @truncate((i * 17) ^ (i >> 5));
    var encoded: ?[*]u8 = null;
    var length: usize = 0;
    try std.testing.expect(dave_buffer_pack(&input, input.len, &encoded, &length));
    defer dave_buffer_free(encoded.?, length);
    var out: [65537]u8 = undefined;
    try std.testing.expect(dave_buffer_unpack(encoded.?, length, &out, input.len));
    try std.testing.expectEqualSlices(u8, &input, out[0..input.len]);
    try std.testing.expect(!dave_buffer_unpack(encoded.?, length - 1, &out, input.len));
    try std.testing.expect(!dave_buffer_unpack(encoded.?, length, &out, input.len - 1));
    try std.testing.expect(!dave_buffer_unpack(encoded.?, length, &out, input.len + 1));
}
