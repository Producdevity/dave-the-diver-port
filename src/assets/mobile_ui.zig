const std = @import("std");
const rebuild = @import("bundle_rebuild.zig");
const serialized = @import("serialized_file.zig");
const types = @import("type_trees.zig");
const recipe = @import("mobile_ui_recipe.zig");

pub const name = recipe.name;

pub fn prepare(directory: std.fs.Dir) !void {
    const path = "assets/aa/Android/" ++ name;
    const input = try directory.openFile(path, .{});
    defer input.close();
    const output = try directory.createFile(path ++ ".patch", .{ .exclusive = true });
    defer output.close();
    errdefer directory.deleteFile(path ++ ".patch") catch {};
    try convert(std.heap.page_allocator, input, output);
    try output.sync();
    try directory.rename(path ++ ".patch", path);
}

pub fn convert(allocator: std.mem.Allocator, input: std.fs.File, output: std.fs.File) !void {
    var source = try rebuild.Source.open(allocator, input, recipe.hash);
    defer source.deinit();
    if (source.nodes.len == 0 or source.nodes.len > 8) return error.InvalidMobileInterface;
    var file = try serialized.File.open(allocator, &source, source.nodes[0]);
    defer file.deinit();
    if (file.objects.len != recipe.original_objects) return error.InvalidMobileInterface;
    const keep = try allocator.alloc(bool, file.objects.len);
    defer allocator.free(keep);
    @memset(keep, false);
    for (recipe.keep, 0..) |index, order| {
        if (index >= keep.len or (order != 0 and index <= recipe.keep[order - 1])) return error.InvalidMobileInterface;
        keep[index] = true;
    }
    const replacements = try allocator.alloc(types.Replacement, recipe.keep.len);
    defer allocator.free(replacements);
    const Edit = struct { object: serialized.Object, bytes: []u8, size: u32 };
    var edits: [recipe.edits.len]Edit = undefined;
    var initialized: usize = 0;
    defer for (edits[0..initialized]) |edit| allocator.free(edit.bytes);
    for (recipe.edits, &edits) |entry, *edit| {
        const object = try file.find(entry.id);
        if (!keep[object.index] or object.class != entry.class or object.size != entry.size or object.size > 4 * 1024 * 1024)
            return error.InvalidMobileInterface;
        const bytes = try allocator.alloc(u8, object.size);
        edit.* = .{ .object = object, .bytes = bytes, .size = 0 };
        initialized += 1;
        var stream = std.io.fixedBufferStream(bytes);
        for (entry.parts) |part| switch (part) {
            .copy => |copy| {
                if (copy.offset > object.size or copy.length > object.size - copy.offset or copy.length > bytes.len - stream.pos)
                    return error.InvalidMobileInterface;
                try file.read(object, copy.offset, bytes[stream.pos..][0..copy.length]);
                stream.pos += copy.length;
            },
            .literal => |literal| try stream.writer().writeAll(literal),
        };
        if (stream.pos == 0) return error.InvalidMobileInterface;
        edit.size = @intCast(stream.pos);
    }
    const original = try allocator.alloc(u8, 48 + file.metadata_size);
    defer allocator.free(original);
    try source.readAt(file.node.offset, original);
    var parts = std.ArrayList(rebuild.Part).init(allocator);
    defer parts.deinit();
    try parts.append(.{ .zeros = 0 });
    try parts.append(.{ .zeros = 0 });
    var cursor: u64 = 0;
    const data_start = file.node.offset + file.data_offset;
    for (recipe.keep, replacements) |index, *replacement| {
        const object = file.objects[index];
        const aligned = std.mem.alignForward(u64, cursor, 8);
        try parts.append(.{ .zeros = aligned - cursor });
        var size = object.size;
        var changed = false;
        for (edits) |edit| if (edit.object.index == index) {
            try parts.append(.{ .literal = edit.bytes[0..edit.size] });
            size = edit.size;
            changed = true;
            break;
        };
        if (!changed) try parts.append(.{ .copy = .{ .offset = data_start + object.offset, .length = size } });
        replacement.* = .{ .index = index, .offset = aligned, .size = size };
        cursor = aligned + size;
    }
    const metadata = try types.select(allocator, original, .{
        .keep = keep,
        .replacements = replacements,
        .file_size = file.data_offset + cursor,
    });
    defer allocator.free(metadata);
    if (metadata.len > file.data_offset) return error.InvalidMobileInterface;
    const metadata_length = 48 + @as(usize, std.mem.readInt(u32, metadata[20..24], .big));
    if (metadata_length > metadata.len) return error.InvalidMobileInterface;
    const data_offset = std.mem.alignForward(u64, metadata_length, 16);
    std.mem.writeInt(u64, metadata[24..32], data_offset + cursor, .big);
    std.mem.writeInt(u64, metadata[32..40], data_offset, .big);
    parts.items[0] = .{ .literal = metadata[0..metadata_length] };
    parts.items[1] = .{ .zeros = data_offset - metadata_length };
    var nodes: [8]rebuild.Node = undefined;
    var copies: [8]rebuild.Part = undefined;
    nodes[0] = .{ .name = file.node.name, .flags = file.node.flags, .parts = parts.items };
    for (source.nodes[1..], 1..) |node, index| {
        copies[index] = .{ .copy = .{ .offset = node.offset, .length = node.length } };
        nodes[index] = .{ .name = node.name, .flags = node.flags, .parts = copies[index..][0..1] };
    }
    try rebuild.rebuild(allocator, &source, output, nodes[0..source.nodes.len]);
}
