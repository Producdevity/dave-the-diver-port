const std = @import("std");
const hierarchy = @import("hierarchy.zig");
const rebuild = @import("bundle_rebuild.zig");
const types = @import("type_trees.zig");

pub const name = "2d89176e3c1ff855b792cf7922800ac1.bundle";
const canvas = 8852722574771004803;
const parent = 8788784629676156291;
// Input is the HUD bundle after harpoon preparation.
const expected = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "049c281afee2d151321b6f11153651f26b318eaf5e7c7cf8dc234825fcb75b7c") catch unreachable;
    break :hash bytes;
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
    var source = try rebuild.Source.open(allocator, input, expected);
    defer source.deinit();
    if (source.nodes.len == 0 or source.nodes.len > 8) return error.InvalidControllerUI;
    var file = try hierarchy.File.open(allocator, &source, source.nodes[0]);
    defer file.deinit();
    if (file.objects.len != 17789) return error.InvalidControllerUI;
    const root = try file.find(canvas);
    const owners = try hierarchy.ownership(allocator, &file, &.{root});
    defer allocator.free(owners);
    if (std.mem.count(u8, owners, &.{0}) != 2014) return error.InvalidControllerUI;
    const data = file.cached_data.?;
    const parent_object = try file.find(parent);
    const children = try hierarchy.children(allocator, &file, parent_object);
    defer allocator.free(children);
    const child_index = index: {
        for (children, 0..) |child, i| if (child.id == canvas) break :index i;
        return error.InvalidControllerUI;
    };
    const parent_bytes = data[@intCast(parent_object.offset)..][0..parent_object.size];
    const at = 56 + child_index * 12;
    std.mem.copyForwards(u8, parent_bytes[at..], parent_bytes[at + 12 ..]);
    std.mem.writeInt(u32, parent_bytes[52..56], @intCast(children.len - 1), .little);
    @memset(parent_bytes[parent_bytes.len - 12 ..], 0);
    const root_bytes = data[@intCast(root.offset)..][0..root.size];
    const descendants = std.mem.readInt(u32, root_bytes[52..56], .little);
    const father = 56 + @as(usize, descendants) * 12;
    if (father > root_bytes.len or 12 > root_bytes.len - father or
        std.mem.readInt(u32, root_bytes[father..][0..4], .little) != 0 or
        std.mem.readInt(i64, root_bytes[father + 4 ..][0..8], .little) != parent) return error.InvalidControllerUI;
    @memset(root_bytes[father..][0..12], 0);

    const asset = try file.find(1);
    if (asset.class != 142 or asset.size > 4 * 1024 * 1024) return error.InvalidControllerUI;
    const asset_bytes = data[@intCast(asset.offset)..][0..asset.size];
    const encoded = try allocator.alloc(u8, asset.size);
    defer allocator.free(encoded);
    const length = try filterPreloads(&file, owners, asset_bytes, encoded);
    @memset(asset_bytes, 0);
    @memcpy(asset_bytes[0..length], encoded[0..length]);
    const metadata = try allocator.alloc(u8, 48 + file.metadata_size);
    defer allocator.free(metadata);
    try source.readAt(file.node.offset, metadata);
    const keep = try allocator.alloc(bool, file.objects.len);
    defer allocator.free(keep);
    @memset(keep, true);
    const selected = try types.select(allocator, metadata, .{ .keep = keep, .replacements = &.{
        .{ .index = parent_object.index, .offset = parent_object.offset, .size = parent_object.size - 12 },
        .{ .index = asset.index, .offset = asset.offset, .size = @intCast(length) },
    } });
    defer allocator.free(selected);
    if (selected.len > file.data_offset) return error.InvalidControllerUI;
    var parts = std.ArrayList(rebuild.Part).init(allocator);
    defer parts.deinit();
    try parts.append(.{ .literal = selected });
    try parts.append(.{ .zeros = file.data_offset - selected.len });
    var cursor: usize = 0;
    while (cursor < data.len) {
        const end = @min(data.len, cursor + 4 * 1024 * 1024);
        try parts.append(.{ .literal = data[cursor..end] });
        cursor = end;
    }
    var nodes: [8]rebuild.Node = undefined;
    var copies: [8]rebuild.Part = undefined;
    nodes[0] = .{ .name = file.node.name, .flags = file.node.flags, .parts = parts.items };
    for (source.nodes[1..], 1..) |node, i| {
        copies[i] = .{ .copy = .{ .offset = node.offset, .length = node.length } };
        nodes[i] = .{ .name = node.name, .flags = node.flags, .parts = copies[i..][0..1] };
    }
    try rebuild.rebuild(allocator, &source, output, nodes[0..source.nodes.len]);
}

fn filterPreloads(file: *hierarchy.File, owners: []const u8, bytes: []const u8, output: []u8) !usize {
    var input = Cursor{ .bytes = bytes };
    _ = try input.string();
    const prefix = input.position;
    const total = try input.integer();
    const expected_counts = [_]u32{ 7586, 8343, 1827, 271, 172, 341, 1000 };
    if (total != 19540) return error.InvalidControllerUI;
    const preloads = try input.take(@as(usize, total) * 12);
    if (try input.integer() != 7) return error.InvalidControllerUI;
    const Container = struct { encoded_name: []const u8, index: u32, count: u32, pointer: []const u8, main: bool };
    var entries: [7]Container = undefined;
    for (&entries) |*entry| {
        const start = input.position;
        const key = try input.string();
        const encoded_name = bytes[start..input.position];
        entry.* = .{ .encoded_name = encoded_name, .index = try input.integer(), .count = try input.integer(), .pointer = try input.take(12), .main = std.mem.eql(u8, key, "Assets/XD/Prefab/XD_Variant/MainCanvas.prefab") };
        if (entry.index > total or entry.count > total - entry.index) return error.InvalidControllerUI;
    }
    for (entries, expected_counts, 0..) |entry, count, i| {
        if (entry.count != count or entry.main != (i == 1)) return error.InvalidControllerUI;
    }
    var stream = std.io.fixedBufferStream(output);
    const writer = stream.writer();
    try writer.writeAll(bytes[0..prefix]);
    try writer.writeInt(u32, total - 2014, .little);
    var counts: [7]u32 = @splat(0);
    for (entries, &counts) |entry, *count| {
        for (entry.index..entry.index + entry.count) |index| {
            const pointer = preloads[index * 12 ..][0..12];
            const id = std.mem.readInt(i64, pointer[4..12], .little);
            if (entry.main and id != 0 and std.mem.readInt(u32, pointer[0..4], .little) == 0 and
                owners[(try file.find(id)).index] == 0) continue;
            try writer.writeAll(pointer);
            count.* += 1;
        }
    }
    for (counts, expected_counts, 0..) |count, original, i| {
        if (count != original - @as(u32, if (i == 1) 2014 else 0)) return error.InvalidControllerUI;
    }
    try writer.writeInt(u32, 7, .little);
    var start: u32 = 0;
    for (entries, counts) |entry, count| {
        try writer.writeAll(entry.encoded_name);
        try writer.writeInt(u32, start, .little);
        try writer.writeInt(u32, count, .little);
        try writer.writeAll(entry.pointer);
        start += count;
    }
    try writer.writeAll(bytes[input.position..]);
    return stream.pos;
}

const Cursor = struct {
    bytes: []const u8,
    position: usize = 0,
    fn take(self: *Cursor, count: usize) ![]const u8 {
        if (count > self.bytes.len - self.position) return error.InvalidControllerUI;
        defer self.position += count;
        return self.bytes[self.position..][0..count];
    }
    fn integer(self: *Cursor) !u32 {
        return std.mem.readInt(u32, (try self.take(4))[0..4], .little);
    }
    fn string(self: *Cursor) ![]const u8 {
        const value = try self.take(try self.integer());
        _ = try self.take(std.mem.alignForward(usize, self.position, 4) - self.position);
        return value;
    }
};

test "controller HUD conversion rejects unsupported input without touching either file" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const input = try tmp.dir.createFile("input", .{ .read = true });
    defer input.close();
    const output = try tmp.dir.createFile("output", .{ .read = true });
    defer output.close();
    try input.writeAll("original");
    try output.writeAll("preserve");
    try std.testing.expectError(error.UnsupportedGameVersion, convert(std.testing.allocator, input, output));
    var bytes: [8]u8 = undefined;
    try std.testing.expectEqual(@as(usize, 8), try input.preadAll(&bytes, 0));
    try std.testing.expectEqualStrings("original", &bytes);
    try std.testing.expectEqual(@as(usize, 8), try output.preadAll(&bytes, 0));
    try std.testing.expectEqualStrings("preserve", &bytes);
}
