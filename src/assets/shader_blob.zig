const std = @import("std");
const lz4 = @import("lz4.zig");
pub const Layout = struct { prefix: u32, blob: u32, tail: u32, size: u32 };
const chunk_size = 256 * 1024;
const max_chunk = 32 * 1024 * 1024;
const max_programs = 131072;
const Program = struct { offset: u32, size: u32, segment: u32, target_offset: u32 = 0, target_segment: u32 = 0 };
const Chunk = struct { offset: u32, encoded: u32, raw: u32 };
const Cursor = struct {
    bytes: []const u8,
    position: usize = 0,
    fn integer(self: *Cursor) !u32 {
        if (self.position > self.bytes.len or 4 > self.bytes.len - self.position) return error.InvalidShader;
        defer self.position += 4;
        return word(self.bytes, self.position);
    }
    fn vector(self: *Cursor) ![]const u8 {
        const count = try self.integer();
        if (count > max_programs or count > (self.bytes.len - self.position) / 4) return error.InvalidShader;
        const at = self.position;
        self.position += @as(usize, count) * 4;
        return self.bytes[at..self.position];
    }
};
fn word(bytes: []const u8, at: usize) u32 {
    return std.mem.readInt(u32, bytes[at..][0..4], .little);
}
const Cache = struct {
    allocator: std.mem.Allocator,
    blob: []const u8,
    offsets: []const u8,
    encoded: []const u8,
    lengths: []const u8,
    segment: usize = std.math.maxInt(usize),
    bytes: []u8 = &.{},
    fn load(self: *Cache, segment: usize) ![]const u8 {
        if (segment >= self.offsets.len / 4) return error.InvalidShader;
        if (segment == self.segment) return self.bytes;
        self.allocator.free(self.bytes);
        self.bytes = &.{};
        self.segment = std.math.maxInt(usize);
        const at = word(self.offsets, segment * 4);
        const size = word(self.encoded, segment * 4);
        const raw = word(self.lengths, segment * 4);
        if (raw == 0 or raw > max_chunk or at > self.blob.len or size > self.blob.len - at) return error.InvalidShader;
        self.bytes = try self.allocator.alloc(u8, raw);
        try lz4.decode(self.blob[at..][0..size], self.bytes);
        self.segment = segment;
        return self.bytes;
    }
    fn deinit(self: *Cache) void {
        self.allocator.free(self.bytes);
    }
};
fn compress(allocator: std.mem.Allocator, file: std.fs.File, chunks: *std.ArrayList(Chunk), bytes: []const u8) !void {
    if (bytes.len == 0 or bytes.len > max_chunk) return error.InvalidShader;
    const storage = try allocator.alloc(u8, try lz4.bound(bytes.len));
    defer allocator.free(storage);
    const encoded = try lz4.encode(bytes, storage);
    const offset = try file.getPos();
    if (offset > std.math.maxInt(u32) or encoded.len > std.math.maxInt(u32) - offset) return error.InvalidShader;
    try file.writeAll(encoded);
    try chunks.append(.{ .offset = @intCast(offset), .encoded = @intCast(encoded.len), .raw = @intCast(bytes.len) });
}
fn array(writer: anytype, chunks: []const Chunk, comptime field: []const u8) !void {
    try writer.writeInt(u32, 1, .little);
    try writer.writeInt(u32, @intCast(chunks.len), .little);
    for (chunks) |chunk| try writer.writeInt(u32, @field(chunk, field), .little);
}

pub fn rewrite(allocator: std.mem.Allocator, bytes: []const u8, layout: Layout, work: std.fs.File, output: std.fs.File) !u32 {
    if (bytes.len != layout.size or layout.blob < 4 or layout.prefix > layout.blob - 4 or
        layout.blob > layout.tail or layout.tail > bytes.len or layout.prefix % 4 != 0 or
        layout.tail % 4 != 0 or work.handle == output.handle) return error.InvalidShader;
    var fields = Cursor{ .bytes = bytes[layout.prefix .. layout.blob - 4] };
    const platforms = try fields.vector();
    if (platforms.len != 8 or !((word(platforms, 0) == 9 and word(platforms, 4) == 18) or
        (word(platforms, 0) == 18 and word(platforms, 4) == 9))) return error.InvalidShader;
    const selected: usize = if (word(platforms, 0) == 9) 0 else 1;
    var vectors: [3][2][]const u8 = undefined;
    for (&vectors) |*group| {
        if (try fields.integer() != 2) return error.InvalidShader;
        for (group) |*vector| vector.* = try fields.vector();
    }
    if (fields.position != fields.bytes.len) return error.InvalidShader;
    const length = word(bytes, layout.blob - 4);
    if (length > layout.tail - layout.blob or std.mem.alignForward(u64, @as(u64, layout.blob) + length, 4) != layout.tail)
        return error.InvalidShader;
    for (bytes[layout.blob + length .. layout.tail]) |byte| if (byte != 0) return error.InvalidShader;
    var cache = Cache{ .allocator = allocator, .blob = bytes[layout.blob..][0..length], .offsets = vectors[0][selected], .encoded = vectors[1][selected], .lengths = vectors[2][selected] };
    defer cache.deinit();
    if (cache.offsets.len != cache.encoded.len or cache.offsets.len != cache.lengths.len) return error.InvalidShader;
    try work.seekTo(0);
    try work.setEndPos(0);
    var chunks = std.ArrayList(Chunk).init(allocator);
    defer chunks.deinit();
    if (cache.offsets.len != 0) {
        const first = try cache.load(0);
        if (first.len < 4) return error.InvalidShader;
        const count = word(first, 0);
        if (count > max_programs or count > (first.len - 4) / 12) return error.InvalidShader;
        const programs = try allocator.alloc(Program, count);
        defer allocator.free(programs);
        var segment: u32 = 1;
        var used: u32 = 0;
        for (programs, 0..) |*program, index| {
            const at = 4 + index * 12;
            program.* = .{ .offset = word(first, at), .size = word(first, at + 4), .segment = word(first, at + 8) };
            if (program.segment >= cache.lengths.len / 4 or program.size == 0 or program.size > max_chunk) return error.InvalidShader;
            const raw_length = word(cache.lengths, program.segment * 4);
            if (program.offset > raw_length or program.size > raw_length - program.offset or
                (program.segment == 0 and program.offset < 4 + count * 12)) return error.InvalidShader;
            if (used != 0 and @as(u64, used) + program.size > chunk_size) {
                segment += 1;
                used = 0;
            }
            program.target_segment = segment;
            program.target_offset = used;
            used += program.size;
        }
        const table = try allocator.alloc(u8, 4 + @as(usize, count) * 12);
        defer allocator.free(table);
        std.mem.writeInt(u32, table[0..4], count, .little);
        for (programs, 0..) |program, index| {
            const at = 4 + index * 12;
            std.mem.writeInt(u32, table[at..][0..4], program.target_offset, .little);
            std.mem.writeInt(u32, table[at + 4 ..][0..4], program.size, .little);
            std.mem.writeInt(u32, table[at + 8 ..][0..4], program.target_segment, .little);
        }
        try compress(allocator, work, &chunks, table);
        var largest: usize = chunk_size;
        for (programs) |program| largest = @max(largest, program.size);
        const buffer = try allocator.alloc(u8, largest);
        defer allocator.free(buffer);
        var current: u32 = 1;
        var position: usize = 0;
        for (programs) |program| {
            if (program.target_segment != current) {
                try compress(allocator, work, &chunks, buffer[0..position]);
                current = program.target_segment;
                position = 0;
            }
            const data = try cache.load(program.segment);
            if (program.size > buffer.len - position) return error.InvalidShader;
            @memcpy(buffer[position..][0..program.size], data[program.offset..][0..program.size]);
            position += program.size;
        }
        if (programs.len != 0) try compress(allocator, work, &chunks, buffer[0..position]);
    }
    const start = try output.getPos();
    const writer = output.writer();
    try writer.writeAll(bytes[0..layout.prefix]);
    try writer.writeInt(u32, 1, .little);
    try writer.writeInt(u32, 9, .little);
    try array(writer, chunks.items, "offset");
    try array(writer, chunks.items, "encoded");
    try array(writer, chunks.items, "raw");
    const blob_length = try work.getPos();
    if (blob_length > std.math.maxInt(u32)) return error.InvalidShader;
    try writer.writeInt(u32, @intCast(blob_length), .little);
    try work.seekTo(0);
    var buffer: [64 * 1024]u8 = undefined;
    var copied: u64 = 0;
    while (true) {
        const read_count = try work.read(&buffer);
        if (read_count == 0) break;
        try writer.writeAll(buffer[0..read_count]);
        copied += read_count;
    }
    if (copied != blob_length) return error.InvalidShader;
    const end = try output.getPos();
    try writer.writeByteNTimes(0, @intCast(std.mem.alignForward(u64, end - start, 4) - (end - start)));
    try writer.writeAll(bytes[layout.tail..]);
    const size = (try output.getPos()) - start;
    if (size > std.math.maxInt(u32)) return error.InvalidShader;
    return @intCast(size);
}

fn fixture(allocator: std.mem.Allocator, overlap: bool) ![]u8 {
    const raw = try allocator.alloc(u8, 40 + 450000);
    defer allocator.free(raw);
    std.mem.writeInt(u32, raw[0..4], 3, .little);
    for (0..3) |index| {
        const at = 4 + index * 12;
        std.mem.writeInt(u32, raw[at..][0..4], if (overlap) 0 else @intCast(40 + index * 150000), .little);
        std.mem.writeInt(u32, raw[at + 4 ..][0..4], 150000, .little);
        std.mem.writeInt(u32, raw[at + 8 ..][0..4], 0, .little);
        @memset(raw[40 + index * 150000 ..][0..150000], @intCast(index + 1));
    }
    const buffer = try allocator.alloc(u8, try lz4.bound(raw.len));
    defer allocator.free(buffer);
    const encoded = try lz4.encode(raw, buffer);
    var bytes = std.ArrayList(u8).init(allocator);
    errdefer bytes.deinit();
    const writer = bytes.writer();
    try writer.writeAll("PRE!");
    try writer.writeInt(u32, 2, .little);
    try writer.writeInt(u32, 9, .little);
    try writer.writeInt(u32, 18, .little);
    for ([_]u32{ 0, @intCast(encoded.len), @intCast(raw.len) }) |value| {
        try writer.writeInt(u32, 2, .little);
        for (0..2) |_| {
            try writer.writeInt(u32, 1, .little);
            try writer.writeInt(u32, value, .little);
        }
    }
    try writer.writeInt(u32, @intCast(encoded.len), .little);
    try writer.writeAll(encoded);
    try writer.writeByteNTimes(0, std.mem.alignForward(usize, bytes.items.len, 4) - bytes.items.len);
    try writer.writeAll("TAIL");
    return bytes.toOwnedSlice();
}

fn fixtureLayout(bytes: []const u8) Layout {
    return .{ .prefix = 4, .blob = 80, .tail = @intCast(bytes.len - 4), .size = @intCast(bytes.len) };
}

test "GLES programs and surrounding data survive a chunked Vulkan removal" {
    const allocator = std.testing.allocator;
    var temporary = std.testing.tmpDir(.{});
    defer temporary.cleanup();
    const work = try temporary.dir.createFile("chunks", .{ .read = true });
    defer work.close();
    const output = try temporary.dir.createFile("output", .{ .read = true });
    defer output.close();
    const original = try fixture(allocator, false);
    defer allocator.free(original);
    const size = try rewrite(allocator, original, fixtureLayout(original), work, output);
    try std.testing.expectEqual(@as(u64, size), try output.getPos());
    try output.seekTo(0);
    const bytes = try output.readToEndAlloc(allocator, size);
    defer allocator.free(bytes);
    try std.testing.expectEqualStrings("PRE!", bytes[0..4]);
    try std.testing.expectEqualStrings("TAIL", bytes[bytes.len - 4 ..]);
    var fields = Cursor{ .bytes = bytes, .position = 4 };
    try std.testing.expectEqualSlices(u8, &.{ 9, 0, 0, 0 }, try fields.vector());
    var vectors: [3][]const u8 = undefined;
    for (&vectors) |*values| {
        try std.testing.expectEqual(@as(u32, 1), try fields.integer());
        values.* = try fields.vector();
    }
    const length = try fields.integer();
    var cache = Cache{ .allocator = allocator, .blob = bytes[fields.position..][0..length], .offsets = vectors[0], .encoded = vectors[1], .lengths = vectors[2] };
    defer cache.deinit();
    try std.testing.expectEqual(@as(usize, 4), cache.lengths.len / 4);
    for (0..4) |index| try std.testing.expect(word(cache.lengths, index * 4) <= chunk_size);
    const table = try allocator.dupe(u8, try cache.load(0));
    defer allocator.free(table);
    try std.testing.expectEqual(@as(u32, 3), word(table, 0));
    for (0..3) |index| {
        const at = 4 + index * 12;
        const data = try cache.load(word(table, at + 8));
        const offset = word(table, at);
        try std.testing.expectEqual(@as(u32, 150000), word(table, at + 4));
        for (data[offset..][0..150000]) |byte| try std.testing.expectEqual(@as(u8, @intCast(index + 1)), byte);
    }
}

test "invalid shader ranges and table overlaps are rejected before output" {
    const allocator = std.testing.allocator;
    var temporary = std.testing.tmpDir(.{});
    defer temporary.cleanup();
    const work = try temporary.dir.createFile("chunks", .{ .read = true });
    defer work.close();
    const output = try temporary.dir.createFile("output", .{ .read = true });
    defer output.close();
    const original = try fixture(allocator, true);
    defer allocator.free(original);
    const layout = fixtureLayout(original);
    try std.testing.expectError(error.InvalidShader, rewrite(allocator, original, layout, work, output));
    var invalid = layout;
    invalid.prefix = invalid.blob;
    try std.testing.expectError(error.InvalidShader, rewrite(allocator, original, invalid, work, output));
    try std.testing.expectError(error.InvalidShader, rewrite(allocator, original[0..79], layout, work, output));
    std.mem.writeInt(u32, original[8..12], 42, .little);
    try std.testing.expectError(error.InvalidShader, rewrite(allocator, original, layout, work, output));
    try std.testing.expectEqual(@as(u64, 0), try output.getPos());
}
