const std = @import("std");
const rebuild = @import("bundle_rebuild.zig");
const serialized = @import("serialized_file.zig");
const types = @import("type_trees.zig");
const name = "f2ab152a90f2533f928b282a0f30b5db.bundle";
const node_name = "CAB-c67a869e4e0bc9c3e82d3e280e7459fe";
const hash = value: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "2fb281deabe634416b342f2ba814c9f62b41cad932dc0e8d9c93287064fee20e") catch unreachable;
    break :value bytes;
};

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
    var source = try rebuild.Source.open(allocator, input, hash);
    defer source.deinit();
    if (source.nodes.len != 9) return error.InvalidTitle;
    var selected: ?usize = null;
    for (source.nodes, 0..) |node, index| if (std.mem.eql(u8, node.name, node_name)) {
        if (selected != null) return error.InvalidTitle;
        selected = index;
    };
    const index = selected orelse return error.InvalidTitle;
    var file = try serialized.File.open(allocator, &source, source.nodes[index]);
    defer file.deinit();
    if (file.objects.len != 9656) return error.InvalidTitle;
    const panel = try file.find(1370);
    const duplicate = try file.find(6571);
    const retained = try file.find(6497);
    if (panel.class != 1 or panel.size != 95 or duplicate.class != 114 or retained.class != 114 or
        duplicate.size != 148 or retained.size != 148) return error.InvalidTitle;
    var first: [148]u8 = undefined;
    var second: [148]u8 = undefined;
    try file.read(duplicate, 0, &first);
    try file.read(retained, 0, &second);
    if (!std.mem.eql(u8, &first, &second)) return error.InvalidTitle;
    var before: [95]u8 = undefined;
    try file.read(panel, 0, &before);
    if (std.mem.readInt(u32, before[0..4], .little) != 5 or before[94] != 0 or
        std.mem.readInt(u32, before[28..32], .little) != 0 or
        std.mem.readInt(i64, before[32..40], .little) != duplicate.id) return error.InvalidTitle;
    var after: [83]u8 = undefined;
    std.mem.writeInt(u32, after[0..4], 4, .little);
    @memcpy(after[4..28], before[4..28]);
    @memcpy(after[28..82], before[40..94]);
    after[82] = 1;
    const keep = try allocator.alloc(bool, file.objects.len);
    defer allocator.free(keep);
    @memset(keep, true);
    keep[duplicate.index] = false;
    const original = try allocator.alloc(u8, 48 + file.metadata_size);
    defer allocator.free(original);
    try source.readAt(file.node.offset, original);
    const metadata = try types.select(allocator, original, .{ .keep = keep, .replacements = &.{.{ .index = panel.index, .offset = panel.offset, .size = after.len }} });
    defer allocator.free(metadata);
    if (metadata.len > file.data_offset) return error.InvalidTitle;
    const data = file.node.offset + file.data_offset;
    const parts = [_]rebuild.Part{
        .{ .literal = metadata },
        .{ .zeros = file.data_offset - metadata.len },
        .{ .copy = .{ .offset = data, .length = panel.offset } },
        .{ .literal = &after },
        .{ .zeros = before.len - after.len },
        .{ .copy = .{ .offset = data + panel.offset + before.len, .length = file.node.length - file.data_offset - panel.offset - before.len } },
    };
    var nodes: [9]rebuild.Node = undefined;
    var copies: [9]rebuild.Part = undefined;
    for (source.nodes, &nodes, &copies, 0..) |node, *destination, *copy, i| {
        copy.* = .{ .copy = .{ .offset = node.offset, .length = node.length } };
        destination.* = .{ .name = node.name, .flags = node.flags, .parts = if (i == index) &parts else copies[i..][0..1] };
    }
    try rebuild.rebuild(allocator, &source, output, &nodes);
}
