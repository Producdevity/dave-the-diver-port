const std = @import("std");
const a = std.heap.c_allocator;
// zstd from the page codecs; std.compress.zlib took ~25 ms per graph on the main thread.
extern fn ZSTD_compressBound(size: usize) usize;
extern fn ZSTD_compress(dst: [*]u8, capacity: usize, src: [*]const u8, size: usize, level: c_int) usize;
extern fn ZSTD_decompress(dst: [*]u8, capacity: usize, src: [*]const u8, size: usize) usize;
extern fn ZSTD_isError(code: usize) c_uint;
pub export fn dave_buffer_pack(data: [*]const u8, size: usize, result: *?[*]u8, length: *usize) bool {
    result.* = null;
    length.* = 0;
    if (size > 32 * 1024 * 1024) return false;
    const scratch = a.alloc(u8, ZSTD_compressBound(size)) catch return false;
    defer a.free(scratch);
    const written = ZSTD_compress(scratch.ptr, scratch.len, data, size, 1);
    if (ZSTD_isError(written) != 0) return false;
    const owned = a.dupe(u8, scratch[0..written]) catch return false;
    result.* = owned.ptr;
    length.* = owned.len;
    return true;
}
pub export fn dave_buffer_unpack(data: [*]const u8, size: usize, result: [*]u8, length: usize) bool {
    const written = ZSTD_decompress(result, length, data, size);
    return ZSTD_isError(written) == 0 and written == length;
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
