const std = @import("std");
const rebuild = @import("bundle_rebuild.zig");
const serialized = @import("serialized_file.zig");
const types = @import("type_trees.zig");
const blob = @import("shader_blob.zig");
const recipe = @import("shader_recipe.zig");

pub fn contains(name: []const u8) bool {
    for (recipe.banks) |bank| if (std.mem.eql(u8, std.fs.path.basename(bank.path), name)) return true;
    return false;
}

pub fn prepare(directory: std.fs.Dir) !void {
    for (recipe.banks, 0..) |bank, index| {
        const input = try directory.openFile(bank.path, .{});
        defer input.close();
        var path_buffer: [160]u8 = undefined;
        const temporary = try std.fmt.bufPrint(&path_buffer, "{s}.patch", .{bank.path});
        const output = try directory.createFile(temporary, .{ .exclusive = true });
        defer output.close();
        errdefer directory.deleteFile(temporary) catch {};
        const objects = try directory.createFile(".shader-objects.work", .{ .exclusive = true, .read = true });
        defer objects.close();
        defer directory.deleteFile(".shader-objects.work") catch {};
        const chunks = try directory.createFile(".shader-chunks.work", .{ .exclusive = true, .read = true });
        defer chunks.close();
        defer directory.deleteFile(".shader-chunks.work") catch {};
        try convert(std.heap.page_allocator, input, output, objects, chunks, index);
        try output.sync();
        try directory.rename(temporary, bank.path);
    }
}

pub fn convert(allocator: std.mem.Allocator, input: std.fs.File, output: std.fs.File, objects: std.fs.File, chunks: std.fs.File, bank_index: usize) !void {
    if (bank_index >= recipe.banks.len or input.handle == objects.handle or input.handle == chunks.handle or
        output.handle == objects.handle or output.handle == chunks.handle or objects.handle == chunks.handle or
        (try std.posix.fstat(objects.handle)).size != 0) return error.InvalidShaderBank;
    const bank = recipe.banks[bank_index];
    var source = try rebuild.Source.open(allocator, input, bank.hash);
    defer source.deinit();
    if (source.nodes.len == 0 or source.nodes.len > 8) return error.InvalidShaderBank;
    var file = try serialized.File.open(allocator, &source, source.nodes[0]);
    defer file.deinit();
    var shader_count: usize = 0;
    for (file.objects) |object| if (object.class == 48) {
        shader_count += 1;
    };
    if (shader_count != bank.objects.len) return error.InvalidShaderBank;
    const Edit = struct { index: u32, offset: u64, size: u32 };
    const edits = try allocator.alloc(Edit, bank.objects.len);
    defer allocator.free(edits);
    for (bank.objects, edits, 0..) |entry, *edit, index| {
        if (index != 0 and entry.id <= bank.objects[index - 1].id) return error.InvalidShaderBank;
        const object = try file.find(entry.id);
        if (object.class != 48 or object.size != entry.size or object.size > 8 * 1024 * 1024) return error.InvalidShaderBank;
        const bytes = try allocator.alloc(u8, object.size);
        defer allocator.free(bytes);
        try file.read(object, 0, bytes);
        edit.* = .{ .index = object.index, .offset = try objects.getPos(), .size = try blob.rewrite(allocator, bytes, .{
            .prefix = entry.prefix,
            .blob = entry.blob,
            .tail = entry.tail,
            .size = entry.size,
        }, chunks, objects) };
    }
    const original = try allocator.alloc(u8, 48 + file.metadata_size);
    defer allocator.free(original);
    try source.readAt(file.node.offset, original);
    const keep = try allocator.alloc(bool, file.objects.len);
    defer allocator.free(keep);
    @memset(keep, true);
    const replacements = try allocator.alloc(types.Replacement, file.objects.len);
    defer allocator.free(replacements);
    var parts = std.ArrayList(rebuild.Part).init(allocator);
    defer parts.deinit();
    try parts.append(.{ .zeros = 0 });
    try parts.append(.{ .zeros = 0 });
    var cursor: u64 = 0;
    var edit_index: usize = 0;
    for (file.objects, replacements) |object, *replacement| {
        const aligned = std.mem.alignForward(u64, cursor, 8);
        try parts.append(.{ .zeros = aligned - cursor });
        var size = object.size;
        if (edit_index < edits.len and edits[edit_index].index == object.index) {
            const edit = edits[edit_index];
            try parts.append(.{ .file = .{ .source = objects, .offset = edit.offset, .length = edit.size } });
            size = edit.size;
            edit_index += 1;
        } else try parts.append(.{ .copy = .{ .offset = file.node.offset + file.data_offset + object.offset, .length = size } });
        replacement.* = .{ .index = object.index, .offset = aligned, .size = size };
        cursor = aligned + size;
    }
    if (edit_index != edits.len) return error.InvalidShaderBank;
    const metadata = try types.select(allocator, original, .{ .keep = keep, .replacements = replacements, .file_size = file.data_offset + cursor });
    defer allocator.free(metadata);
    const metadata_length = 48 + @as(usize, std.mem.readInt(u32, metadata[20..24], .big));
    if (metadata_length > metadata.len) return error.InvalidShaderBank;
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
