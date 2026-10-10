const std = @import("std");
const bundle = @import("bundle.zig");

pub const Recipe = struct {
    bytes: []const u8,
    records: usize,
    sets: usize,
    words: usize,
    source_size: u32,
    set_base: usize,
    pool_base: usize,

    pub fn parse(bytes: []const u8) !Recipe {
        if (bytes.len < 24 or !std.mem.eql(u8, bytes[0..8], "DDEPS001")) return error.InvalidDependencyRecipe;
        const records = word(bytes, 8);
        const sets = word(bytes, 12);
        const words = word(bytes, 16);
        const size = word(bytes, 20);
        if (records == 0 or records > 100000 or sets == 0 or sets > 20000 or words == 0 or words > 200000 or
            size < 28 or size > 32 * 1024 * 1024) return error.InvalidDependencyRecipe;
        const set_base = 24 + @as(usize, records) * 6;
        const pool_base = set_base + @as(usize, sets) * 6;
        if (pool_base + @as(usize, words) * 4 != bytes.len) return error.InvalidDependencyRecipe;
        var previous: u32 = 0;
        for (0..records) |index| {
            const at = 24 + index * 6;
            const location = word(bytes, at);
            if (location > size - 28 or (index != 0 and location <= previous) or half(bytes, at + 4) >= sets)
                return error.InvalidDependencyRecipe;
            previous = location;
        }
        for (0..sets) |index| {
            const at = set_base + index * 6;
            const offset = word(bytes, at);
            const count = half(bytes, at + 4);
            if (count == 0 or count > 1024 or offset > words or count > words - offset)
                return error.InvalidDependencyRecipe;
        }
        return .{ .bytes = bytes, .records = records, .sets = sets, .words = words, .source_size = size, .set_base = set_base, .pool_base = pool_base };
    }

    fn dependencies(self: Recipe, index: usize) []const u8 {
        const at = self.set_base + index * 6;
        const start = self.pool_base + @as(usize, word(self.bytes, at)) * 4;
        return self.bytes[start..][0 .. @as(usize, half(self.bytes, at + 4)) * 4];
    }
};

fn word(bytes: []const u8, at: usize) u32 {
    return std.mem.readInt(u32, bytes[at..][0..4], .little);
}
fn half(bytes: []const u8, at: usize) u16 {
    return std.mem.readInt(u16, bytes[at..][0..2], .little);
}

pub fn prepare(source: std.fs.File, output: std.fs.File, expected: [32]u8) !void {
    try apply(std.heap.page_allocator, source, output, expected, @embedFile("catalogue-dependencies.bin"));
}

pub fn apply(allocator: std.mem.Allocator, source: std.fs.File, output: std.fs.File, expected: [32]u8, bytes: []const u8) !void {
    const recipe = try Recipe.parse(bytes);
    if (!std.mem.eql(u8, &try bundle.hash(source), &expected)) return error.UnsupportedGameVersion;
    if ((try std.posix.fstat(source.handle)).size != recipe.source_size) return error.InvalidCatalogue;
    for (0..recipe.records) |index| {
        const at = 24 + index * 6;
        try validate(source, recipe.source_size, word(bytes, at), recipe.dependencies(half(bytes, at + 4)));
    }
    try source.seekTo(0);
    try output.seekTo(0);
    try output.setEndPos(0);
    var buffer: [64 * 1024]u8 = undefined;
    var copied: u64 = 0;
    while (true) {
        const count = try source.read(&buffer);
        if (count == 0) break;
        try output.writeAll(buffer[0..count]);
        copied += count;
    }
    if (copied != recipe.source_size) return error.InvalidCatalogue;
    const pointers = try allocator.alloc(u32, recipe.sets);
    defer allocator.free(pointers);
    var end = copied;
    for (pointers, 0..) |*pointer, index| {
        const values = recipe.dependencies(index);
        const aligned = std.mem.alignForward(u64, end, 4);
        try output.writer().writeByteNTimes(0, @intCast(aligned - end));
        try output.writer().writeInt(u32, @intCast(values.len), .little);
        pointer.* = @intCast(aligned + 4);
        try output.writeAll(values);
        end = aligned + 4 + values.len;
    }
    for (0..recipe.records) |index| {
        const at = 24 + index * 6;
        try output.seekTo(@as(u64, word(bytes, at)) + 12);
        try output.writer().writeInt(u32, pointers[half(bytes, at + 4)], .little);
    }
}

fn validate(source: std.fs.File, size: u32, location: u32, kept: []const u8) !void {
    var pointer: [4]u8 = undefined;
    try source.seekTo(@as(u64, location) + 12);
    try source.reader().readNoEof(&pointer);
    const at = word(&pointer, 0);
    if (at < 4 or at > size) return error.InvalidCatalogue;
    try source.seekTo(at - 4);
    try source.reader().readNoEof(&pointer);
    const length = word(&pointer, 0);
    if (length == 0 or length > 4096 or length % 4 != 0 or length > size - at or kept.len > length)
        return error.InvalidCatalogue;
    var storage: [4096]u8 = undefined;
    const original = storage[0..length];
    try source.reader().readNoEof(original);
    if (word(original, 0) != word(kept, 0)) return error.InvalidCatalogue;
    var cursor: usize = 0;
    var selected: usize = 0;
    while (selected < kept.len) : (selected += 4) {
        const value = word(kept, selected);
        if (value > size - 28) return error.InvalidCatalogue;
        while (cursor < original.len and word(original, cursor) != value) : (cursor += 4) {}
        if (cursor == original.len) return error.InvalidCatalogue;
        cursor += 4;
    }
}

fn fixtureRecipe() [44]u8 {
    var bytes = [_]u8{0} ** 44;
    @memcpy(bytes[0..8], "DDEPS001");
    std.mem.writeInt(u32, bytes[8..12], 1, .little);
    std.mem.writeInt(u32, bytes[12..16], 1, .little);
    std.mem.writeInt(u32, bytes[16..20], 2, .little);
    std.mem.writeInt(u32, bytes[20..24], 160, .little);
    std.mem.writeInt(u32, bytes[24..28], 40, .little);
    std.mem.writeInt(u16, bytes[34..36], 2, .little);
    std.mem.writeInt(u32, bytes[36..40], 40, .little);
    std.mem.writeInt(u32, bytes[40..44], 96, .little);
    return bytes;
}

test "dependency recipe rejects truncation, invalid dimensions and references" {
    const bytes = fixtureRecipe();
    const recipe = try Recipe.parse(&bytes);
    try std.testing.expectEqualSlices(u8, bytes[36..44], recipe.dependencies(0));
    for (0..bytes.len) |length| try std.testing.expectError(error.InvalidDependencyRecipe, Recipe.parse(bytes[0..length]));
    for ([_]usize{ 0, 8, 12, 16, 24, 28, 30, 34 }) |at| {
        var invalid = bytes;
        invalid[at] = 255;
        try std.testing.expectError(error.InvalidDependencyRecipe, Recipe.parse(&invalid));
    }
    var invalid_size = bytes;
    std.mem.writeInt(u32, invalid_size[20..24], 0, .little);
    try std.testing.expectError(error.InvalidDependencyRecipe, Recipe.parse(&invalid_size));
    const production = try Recipe.parse(@embedFile("catalogue-dependencies.bin"));
    try std.testing.expectEqual(@as(usize, 66772), production.records);
    try std.testing.expectEqual(@as(usize, 8610), production.sets);
}

test "dependency preparation preserves input and all unrelated bytes" {
    var temporary = std.testing.tmpDir(.{});
    defer temporary.cleanup();
    const source = try temporary.dir.createFile("source", .{ .read = true });
    defer source.close();
    const output = try temporary.dir.createFile("output", .{ .read = true });
    defer output.close();
    var original = [_]u8{0x55} ** 160;
    std.mem.writeInt(u32, original[52..56], 120, .little);
    std.mem.writeInt(u32, original[116..120], 12, .little);
    std.mem.writeInt(u32, original[120..124], 40, .little);
    std.mem.writeInt(u32, original[124..128], 68, .little);
    std.mem.writeInt(u32, original[128..132], 96, .little);
    try source.writeAll(&original);
    const expected = try bundle.hash(source);
    const recipe = fixtureRecipe();
    try apply(std.testing.allocator, source, output, expected, &recipe);
    try output.seekTo(0);
    var result: [172]u8 = undefined;
    try output.reader().readNoEof(&result);
    try std.testing.expectEqual(@as(u64, result.len), @as(u64, @intCast((try std.posix.fstat(output.handle)).size)));
    try std.testing.expectEqualSlices(u8, original[0..52], result[0..52]);
    try std.testing.expectEqualSlices(u8, original[56..], result[56..160]);
    try std.testing.expectEqual(@as(u32, 164), word(&result, 52));
    try std.testing.expectEqual(@as(u32, 8), word(&result, 160));
    try std.testing.expectEqualSlices(u8, recipe[36..], result[164..]);
    try std.testing.expectEqualSlices(u8, &expected, &try bundle.hash(source));
}

test "invalid dependency selection leaves the destination unchanged" {
    var temporary = std.testing.tmpDir(.{});
    defer temporary.cleanup();
    const source = try temporary.dir.createFile("source", .{ .read = true });
    defer source.close();
    const output = try temporary.dir.createFile("output", .{ .read = true });
    defer output.close();
    var original = [_]u8{0} ** 160;
    std.mem.writeInt(u32, original[52..56], 120, .little);
    std.mem.writeInt(u32, original[116..120], 12, .little);
    std.mem.writeInt(u32, original[120..124], 40, .little);
    std.mem.writeInt(u32, original[124..128], 68, .little);
    std.mem.writeInt(u32, original[128..132], 96, .little);
    try source.writeAll(&original);
    try output.writeAll("preserve");
    const expected = try bundle.hash(source);
    const bytes = fixtureRecipe();
    try std.testing.expectError(error.UnsupportedGameVersion, apply(std.testing.allocator, source, output, [_]u8{0} ** 32, &bytes));
    for ([_][2]u32{ .{ 96, 40 }, .{ 40, 40 }, .{ 40, 70 }, .{ 40, 140 } }) |values| {
        var invalid = bytes;
        std.mem.writeInt(u32, invalid[36..40], values[0], .little);
        std.mem.writeInt(u32, invalid[40..44], values[1], .little);
        try std.testing.expectError(error.InvalidCatalogue, apply(std.testing.allocator, source, output, expected, &invalid));
    }
    try output.seekTo(0);
    var preserved: [8]u8 = undefined;
    try output.reader().readNoEof(&preserved);
    try std.testing.expectEqualSlices(u8, "preserve", &preserved);
}
