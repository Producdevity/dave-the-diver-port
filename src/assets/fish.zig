const std = @import("std");
const hierarchy = @import("hierarchy.zig");
const rebuild = @import("bundle_rebuild.zig");
const types = @import("type_trees.zig");
const catalogue_strings = @import("catalogue_strings.zig");
pub const recipe = @import("fish_recipe.zig");

pub fn contains(name: []const u8) bool {
    for (recipe.banks) |bank| if (std.mem.eql(u8, bank.name, name)) return true;
    return false;
}

pub fn prepare(directory: std.fs.Dir) !void {
    const catalogue = try directory.openFile("assets/aa/catalog.bin", .{});
    defer catalogue.close();
    if (!std.mem.eql(u8, &try @import("bundle.zig").hash(catalogue), &@import("scene.zig").catalogue_hash))
        return error.UnsupportedGameVersion;
    const bindings = try directory.createFile("fish-bindings.bin.patch", .{ .exclusive = true });
    defer bindings.close();
    errdefer directory.deleteFile("fish-bindings.bin.patch") catch {};
    var buffer = std.io.bufferedWriter(bindings.writer());
    const writer = buffer.writer();
    try writer.writeAll("DDFISH01");
    const count = comptime total: {
        var result: u32 = 0;
        for (recipe.banks) |bank| result += bank.bindings.len;
        break :total result;
    };
    try writer.writeInt(u32, count, .little);
    for (recipe.banks) |bank| {
        var path_buffer: [128]u8 = undefined;
        const path = try std.fmt.bufPrint(&path_buffer, "assets/aa/Android/{s}", .{bank.name});
        var temporary_buffer: [160]u8 = undefined;
        const temporary = try std.fmt.bufPrint(&temporary_buffer, "{s}.patch", .{path});
        const input = try directory.openFile(path, .{});
        defer input.close();
        const output = try directory.createFile(temporary, .{ .exclusive = true });
        defer output.close();
        errdefer directory.deleteFile(temporary) catch {};
        try convert(std.heap.page_allocator, input, output, catalogue, bank, writer);
        try output.sync();
        try directory.rename(temporary, path);
    }
    try buffer.flush();
    try bindings.sync();
    try directory.rename("fish-bindings.bin.patch", "fish-bindings.bin");
}

pub fn convert(allocator: std.mem.Allocator, input: std.fs.File, output: std.fs.File, catalogue: std.fs.File, bank: recipe.Bank, writer: anytype) !void {
    var source = try rebuild.Source.open(allocator, input, bank.hash);
    defer source.deinit();
    if (source.nodes.len == 0 or source.nodes.len > 8 or source.nodes[0].flags & 4 == 0) return error.InvalidFishBundle;
    var file = try hierarchy.File.open(allocator, &source, source.nodes[0]);
    defer file.deinit();
    try file.cacheData(16 * 1024 * 1024);
    const data = file.cached_data.?;
    for (bank.bindings) |binding| {
        const object = try file.find(binding.object);
        if (object.class != 114 or binding.offset > object.size or 12 > object.size - binding.offset or
            binding.kind > 2 or (binding.kind == 0 and binding.index != -1) or (binding.kind != 0 and binding.index < 0)) return error.InvalidFishBundle;
        var pointer: [12]u8 = undefined;
        try file.read(object, 0, &pointer);
        if (std.mem.readInt(u32, pointer[0..4], .little) != 0) return error.InvalidFishBundle;
        const path = try hierarchy.path(allocator, &file, try file.find(std.mem.readInt(i64, pointer[4..12], .little)), bank.root);
        defer allocator.free(path);
        var key_buffer: [2048]u8 = undefined;
        const key = try catalogue_strings.read(catalogue, binding.key, &key_buffer);
        if (key.len == 0) return error.InvalidFishBundle;
        const at: usize = @intCast(object.offset + binding.offset);
        if (std.mem.readInt(i64, data[at + 4 ..][0..8], .little) == 0) return error.InvalidFishBundle;
        @memset(data[at..][0..12], 0);
        try writer.writeInt(u16, @intCast(path.len), .little);
        try writer.writeInt(u16, @intCast(key.len), .little);
        try writer.writeByte(binding.kind);
        try writer.writeByte(0);
        try writer.writeInt(i16, binding.index, .little);
        try writer.writeAll(path);
        try writer.writeAll(key);
    }
    const object = try file.find(1);
    const edit = bank.asset;
    if (object.class != 142 or edit.original_size != object.size or edit.data != file.node.offset + file.data_offset + object.offset or object.size > 4 * 1024 * 1024) return error.InvalidFishBundle;
    const original = data[@intCast(object.offset)..][0..object.size];
    const asset = try allocator.alloc(u8, object.size);
    defer allocator.free(asset);
    @memset(asset, 0);
    var stream = std.io.fixedBufferStream(asset);
    for (edit.parts) |part| switch (part) {
        .copy => |copy| {
            if (copy.offset > original.len or copy.length > original.len - copy.offset) return error.InvalidFishBundle;
            try stream.writer().writeAll(original[copy.offset..][0..copy.length]);
        },
        .literal => |bytes| try stream.writer().writeAll(bytes),
    };
    if (stream.pos == 0) return error.InvalidFishBundle;
    @memcpy(original, asset);
    const metadata = try allocator.alloc(u8, 48 + file.metadata_size);
    defer allocator.free(metadata);
    try source.readAt(file.node.offset, metadata);
    const keep = try allocator.alloc(bool, file.objects.len);
    defer allocator.free(keep);
    @memset(keep, true);
    const selected = try types.select(allocator, metadata, .{ .keep = keep, .replacements = &.{.{ .index = object.index, .offset = object.offset, .size = @intCast(stream.pos) }} });
    defer allocator.free(selected);
    var parts = std.ArrayList(rebuild.Part).init(allocator);
    defer parts.deinit();
    try parts.append(.{ .literal = selected });
    if (selected.len > file.data_offset) return error.InvalidFishBundle;
    try parts.append(.{ .zeros = file.data_offset - selected.len });
    var at: usize = 0;
    while (at < data.len) {
        const end = @min(data.len, at + 4 * 1024 * 1024);
        try parts.append(.{ .literal = data[at..end] });
        at = end;
    }
    var nodes: [8]rebuild.Node = undefined;
    var copies: [8]rebuild.Part = undefined;
    nodes[0] = .{ .name = file.node.name, .flags = file.node.flags, .parts = parts.items };
    for (source.nodes[1..], 1..) |node, index| {
        copies[index] = .{ .copy = .{ .offset = node.offset, .length = node.length } };
        nodes[index] = .{ .name = node.name, .flags = node.flags, .parts = copies[index..][0..1] };
    }
    try rebuild.rebuild(allocator, &source, output, nodes[0..source.nodes.len]);
}
