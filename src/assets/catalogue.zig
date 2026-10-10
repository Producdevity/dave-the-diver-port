const std = @import("std");

pub const Alias = struct { key: []const u8, internal: []const u8, location: u32, count: u32, dependencies: []const u32 };

pub fn appendAliases(allocator: std.mem.Allocator, source: std.fs.File, output: std.fs.File, string_type: u32, aliases: []const Alias) !void {
    const size = (try std.posix.fstat(source.handle)).size;
    if (size < 32 or size > 32 * 1024 * 1024 or string_type >= size or aliases.len == 0 or aliases.len > 32) return error.InvalidCatalogue;
    var header: [32]u8 = undefined;
    if (try source.preadAll(&header, 0) != header.len) return error.InvalidCatalogue;
    if (std.mem.readInt(u32, header[0..4], .little) != 0x0de38942 or std.mem.readInt(u32, header[4..8], .little) != 2)
        return error.InvalidCatalogue;
    const keys_at = std.mem.readInt(u32, header[8..12], .little);
    const keys_size = try arraySize(source, @intCast(size), keys_at, 8);
    if (keys_size > 2 * 1024 * 1024) return error.InvalidCatalogue;
    const keys = try allocator.alloc(u8, keys_size + aliases.len * 8);
    defer allocator.free(keys);
    if (try source.preadAll(keys[0..keys_size], keys_at) != keys_size) return error.InvalidCatalogue;
    for (aliases, 0..) |alias, index| {
        if (alias.key.len == 0 or alias.key.len > 256 or alias.internal.len == 0 or alias.internal.len > 512 or
            alias.location > size - 28 or alias.count > 1024 or alias.dependencies.len == 0 or alias.dependencies.len > alias.count)
            return error.InvalidCatalogue;
        for (aliases[0..index]) |previous| if (std.mem.eql(u8, alias.key, previous.key)) return error.InvalidCatalogue;
        var words: [28]u8 = undefined;
        if (try source.preadAll(&words, alias.location) != words.len) return error.InvalidCatalogue;
        const dependencies_at = std.mem.readInt(u32, words[12..16], .little);
        if (try arraySize(source, @intCast(size), dependencies_at, 4) != alias.count * 4) return error.InvalidCatalogue;
        var original: [4096]u8 = undefined;
        if (try source.preadAll(original[0 .. alias.count * 4], dependencies_at) != alias.count * 4) return error.InvalidCatalogue;
        if (alias.dependencies[0] != std.mem.readInt(u32, original[0..4], .little)) return error.InvalidCatalogue;
        for (alias.dependencies, 0..) |pointer, i| {
            if (pointer > size - 28 or std.mem.indexOfScalar(u32, alias.dependencies[0..i], pointer) != null) return error.InvalidCatalogue;
            var found = false;
            for (0..alias.count) |n| found = found or std.mem.readInt(u32, original[n * 4 ..][0..4], .little) == pointer;
            if (!found) return error.InvalidCatalogue;
        }
    }
    try output.seekFromEnd(0);
    for (aliases, 0..) |alias, index| {
        var words: [28]u8 = undefined;
        if (try source.preadAll(&words, alias.location) != words.len) return error.InvalidCatalogue;
        const key_at = try writeArray(output, alias.key);
        const remap_at = try position(output);
        try output.writer().writeInt(u32, key_at, .little);
        try output.writer().writeInt(u32, 0, .little);
        const object_at = try position(output);
        try output.writer().writeInt(u32, string_type, .little);
        try output.writer().writeInt(u32, remap_at, .little);
        std.mem.writeInt(u32, words[0..4], key_at, .little);
        std.mem.writeInt(u32, words[4..8], try writeArray(output, alias.internal), .little);
        var dependencies: [4096]u8 = undefined;
        for (alias.dependencies, 0..) |value, i| std.mem.writeInt(u32, dependencies[i * 4 ..][0..4], value, .little);
        std.mem.writeInt(u32, words[12..16], try writeArray(output, dependencies[0 .. alias.dependencies.len * 4]), .little);
        const location_at = try position(output);
        try output.writeAll(&words);
        var location_bytes: [4]u8 = undefined;
        std.mem.writeInt(u32, &location_bytes, location_at, .little);
        const locations_at = try writeArray(output, &location_bytes);
        const entry = keys[keys_size + index * 8 ..][0..8];
        std.mem.writeInt(u32, entry[0..4], object_at, .little);
        std.mem.writeInt(u32, entry[4..8], locations_at, .little);
    }
    const at = try writeArray(output, keys);
    var pointer: [4]u8 = undefined;
    std.mem.writeInt(u32, &pointer, at, .little);
    try output.pwriteAll(&pointer, 8);
    try output.sync();
}

fn arraySize(file: std.fs.File, size: u64, at: u32, stride: u32) !u32 {
    if (at < 4 or at > size) return error.InvalidCatalogue;
    var bytes: [4]u8 = undefined;
    if (try file.preadAll(&bytes, at - 4) != bytes.len) return error.InvalidCatalogue;
    const count = std.mem.readInt(u32, &bytes, .little);
    if (count % stride != 0 or count > size - at) return error.InvalidCatalogue;
    return count;
}

fn position(file: std.fs.File) !u32 {
    const at = try file.getPos();
    if (at > 32 * 1024 * 1024) return error.InvalidCatalogue;
    return @intCast(at);
}

fn writeArray(file: std.fs.File, bytes: []const u8) !u32 {
    if (bytes.len > 2 * 1024 * 1024) return error.InvalidCatalogue;
    try file.writer().writeInt(u32, @intCast(bytes.len), .little);
    const at = try position(file);
    try file.writeAll(bytes);
    return at;
}
