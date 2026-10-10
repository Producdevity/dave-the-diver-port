const std = @import("std");
const rebuild = @import("bundle_rebuild.zig");
const serialized = @import("serialized_file.zig");
const types = @import("type_trees.zig");

pub const Part = union(enum) {
    copy: struct { offset: u32, length: u32 },
    copy_from: struct { id: i64, offset: u32, length: u32 },
    literal: []const u8,
    references: struct { offset: u32, indices: []const u32 },
};

fn objectBytes(allocator: std.mem.Allocator, file: *serialized.File, object: serialized.Object, parts: []const Part) ![]u8 {
    if (object.size > 4 * 1024 * 1024) return error.InvalidObjectRecipe;
    var capacity: usize = 0;
    for (parts) |part| {
        const length: usize = switch (part) {
            .copy => |copy| value: {
                if (copy.offset > object.size or copy.length > object.size - copy.offset)
                    return error.InvalidObjectRecipe;
                break :value copy.length;
            },
            .literal => |literal| literal.len,
            .copy_from => |copy| value: {
                const other = try file.find(copy.id);
                if (copy.offset > other.size or copy.length > other.size - copy.offset)
                    return error.InvalidObjectRecipe;
                break :value copy.length;
            },
            .references => |references| value: {
                if (references.offset > object.size) return error.InvalidObjectRecipe;
                for (references.indices) |index|
                    if (index >= (object.size - references.offset) / 12)
                        return error.InvalidObjectRecipe;
                if (references.indices.len > 4 * 1024 * 1024 / 12) return error.InvalidObjectRecipe;
                break :value references.indices.len * 12;
            },
        };
        if (length > 4 * 1024 * 1024 - capacity) return error.InvalidObjectRecipe;
        capacity += length;
    }
    if (capacity == 0) return error.InvalidObjectRecipe;
    const bytes = try allocator.alloc(u8, capacity);
    errdefer allocator.free(bytes);
    var stream = std.io.fixedBufferStream(bytes);
    for (parts) |part| switch (part) {
        .copy => |copy| {
            if (copy.offset > object.size or copy.length > object.size - copy.offset or copy.length > bytes.len - stream.pos)
                return error.InvalidObjectRecipe;
            try file.read(object, copy.offset, bytes[stream.pos..][0..copy.length]);
            stream.pos += copy.length;
        },
        .literal => |literal| try stream.writer().writeAll(literal),
        .copy_from => |copy| {
            const other = try file.find(copy.id);
            try file.read(other, copy.offset, bytes[stream.pos..][0..copy.length]);
            stream.pos += copy.length;
        },
        .references => |references| {
            if (references.indices.len == 0) continue;
            var count: usize = 0;
            for (references.indices) |index| count = @max(count, @as(usize, index) + 1);
            const table = try allocator.alloc(u8, count * 12);
            defer allocator.free(table);
            try file.read(object, references.offset, table);
            for (references.indices) |index|
                try stream.writer().writeAll(table[@as(usize, index) * 12 ..][0..12]);
        },
    };
    if (stream.pos == 0) return error.InvalidObjectRecipe;
    if (stream.pos != bytes.len) return error.InvalidObjectRecipe;
    return bytes;
}

pub fn convert(allocator: std.mem.Allocator, input: std.fs.File, output: std.fs.File, comptime recipe: type) !void {
    return convertWithContext(allocator, input, output, recipe, {});
}

pub fn convertWithContext(allocator: std.mem.Allocator, input: std.fs.File, output: std.fs.File, comptime recipe: type, context: anytype) !void {
    var source = try rebuild.Source.open(allocator, input, recipe.hash);
    defer source.deinit();
    if (source.nodes.len == 0 or source.nodes.len > 8) return error.InvalidObjectRecipe;
    const node_index = if (@hasDecl(recipe, "node_index")) recipe.node_index else 0;
    if (node_index >= source.nodes.len) return error.InvalidObjectRecipe;
    var file = try serialized.File.open(allocator, &source, source.nodes[node_index]);
    defer file.deinit();
    if (file.objects.len != recipe.original_objects) return error.InvalidObjectRecipe;
    const keep = try allocator.alloc(bool, file.objects.len);
    defer allocator.free(keep);
    @memset(keep, false);
    for (recipe.keep, 0..) |index, order| {
        if (index >= keep.len or (order != 0 and index <= recipe.keep[order - 1])) return error.InvalidObjectRecipe;
        keep[index] = true;
    }
    const replacements = try allocator.alloc(types.Replacement, recipe.keep.len);
    defer allocator.free(replacements);
    const addition_count = if (@hasDecl(recipe, "additions")) recipe.additions.len else 0;
    const Edit = struct { object: serialized.Object, bytes: []u8, type_index: ?u32 = null, added_id: ?i64 = null };
    var edits: [recipe.edits.len + addition_count]Edit = undefined;
    var initialized: usize = 0;
    defer for (edits[0..initialized]) |edit| allocator.free(edit.bytes);
    for (recipe.edits, edits[0..recipe.edits.len]) |entry, *edit| {
        const object = try file.find(entry.id);
        if (!keep[object.index] or object.class != entry.class or object.size != entry.size)
            return error.InvalidObjectRecipe;
        edit.* = .{ .object = object, .bytes = try objectBytes(allocator, &file, object, entry.parts), .type_index = if (@hasField(@TypeOf(entry), "type_index")) entry.type_index else null };
        initialized += 1;
    }
    if (@hasDecl(recipe, "additions")) for (recipe.additions, edits[recipe.edits.len..]) |entry, *edit| {
        if (@hasField(@TypeOf(entry), "derived")) if (entry.derived) |index| {
            edit.* = .{ .object = .{ .index = 0, .id = entry.id, .offset = 0, .size = 0, .class = entry.class }, .bytes = try context.derive(&file, index), .type_index = entry.type_index, .added_id = entry.id };
            initialized += 1;
            continue;
        };
        const object = try file.find(entry.template);
        if (object.class != entry.class or object.size != entry.size) return error.InvalidObjectRecipe;
        edit.* = .{ .object = object, .bytes = try objectBytes(allocator, &file, object, entry.parts), .type_index = entry.type_index, .added_id = entry.id };
        initialized += 1;
    };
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
        var type_index: ?u32 = null;
        for (edits) |edit| if (edit.added_id == null and edit.object.index == index) {
            try parts.append(.{ .literal = edit.bytes });
            size = @intCast(edit.bytes.len);
            changed = true;
            type_index = edit.type_index;
            break;
        };
        if (!changed) try parts.append(.{ .copy = .{ .offset = data_start + object.offset, .length = size } });
        replacement.* = .{ .index = index, .offset = aligned, .size = size, .type_index = type_index };
        cursor = aligned + size;
    }
    var added: [addition_count]types.Addition = undefined;
    for (edits[recipe.edits.len..], &added) |edit, *object| {
        const aligned = std.mem.alignForward(u64, cursor, 8);
        try parts.append(.{ .zeros = aligned - cursor });
        try parts.append(.{ .literal = edit.bytes });
        object.* = .{ .id = edit.added_id.?, .offset = aligned, .size = @intCast(edit.bytes.len), .type_index = edit.type_index.? };
        cursor = aligned + edit.bytes.len;
    }
    const metadata = try types.select(allocator, original, .{
        .keep = keep,
        .replacements = replacements,
        .added_objects = &added,
        .added_types = if (@hasDecl(recipe, "added_types")) &recipe.added_types else &.{},
        .file_size = file.data_offset + cursor,
    });
    defer allocator.free(metadata);
    const metadata_length = 48 + @as(usize, std.mem.readInt(u32, metadata[20..24], .big));
    if (metadata_length > metadata.len) return error.InvalidObjectRecipe;
    const data_offset = std.mem.alignForward(u64, metadata_length, 16);
    std.mem.writeInt(u64, metadata[24..32], data_offset + cursor, .big);
    std.mem.writeInt(u64, metadata[32..40], data_offset, .big);
    parts.items[0] = .{ .literal = metadata[0..metadata_length] };
    parts.items[1] = .{ .zeros = data_offset - metadata_length };
    var nodes: [8]rebuild.Node = undefined;
    var copies: [8]rebuild.Part = undefined;
    for (source.nodes, 0..) |node, index| {
        if (index == node_index) {
            nodes[index] = .{ .name = file.node.name, .flags = file.node.flags, .parts = parts.items };
            continue;
        }
        copies[index] = .{ .copy = .{ .offset = node.offset, .length = node.length } };
        nodes[index] = .{ .name = node.name, .flags = node.flags, .parts = copies[index..][0..1] };
    }
    try rebuild.rebuild(allocator, &source, output, nodes[0..source.nodes.len]);
}
