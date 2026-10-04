const std = @import("std");
const bundle = @import("bundle");
const allocator = std.testing.allocator;

fn fixture(file: std.fs.File, at_end: bool) !void {
    var header = std.ArrayList(u8).init(allocator);
    defer header.deinit();
    var writer = header.writer();
    try writer.writeAll("UnityFS\x00");
    try writer.writeInt(u32, 8, .big);
    try writer.writeAll("5.x.x\x006000.0.78f1\x00");
    const size_offset = header.items.len;
    try writer.writeInt(u64, 0, .big);
    var info = std.ArrayList(u8).init(allocator);
    defer info.deinit();
    var directory = info.writer();
    try directory.writeByteNTimes(0, 16);
    try directory.writeInt(u32, 3, .big);
    for ([_][3]u32{ .{ 13, 14, 2 }, .{ 20, 10, 3 }, .{ 6, 7, 2 } }) |block| {
        try directory.writeInt(u32, block[0], .big);
        try directory.writeInt(u32, block[1], .big);
        try directory.writeInt(u16, @intCast(block[2]), .big);
    }
    try directory.writeInt(u32, 1, .big);
    try directory.writeInt(u64, 0, .big);
    try directory.writeInt(u64, 39, .big);
    try directory.writeInt(u32, 4, .big);
    try directory.writeAll("test\x00");
    try writer.writeInt(u32, @intCast(info.items.len), .big);
    try writer.writeInt(u32, @intCast(info.items.len), .big);
    try writer.writeInt(u32, if (at_end) 0x2c0 else 0x240, .big);
    try writer.writeByteNTimes(0, std.mem.alignForward(usize, header.items.len, 16) - header.items.len);
    var contents = std.ArrayList(u8).init(allocator);
    defer contents.deinit();
    try contents.appendSlice(header.items);
    if (!at_end) {
        try contents.appendSlice(info.items);
        try contents.appendNTimes(0, std.mem.alignForward(usize, contents.items.len, 16) - contents.items.len);
    }
    try contents.appendSlice("\xd0hello world!!\x1aA\x01\x00\x50abcde\x60SOURCE");
    if (at_end) try contents.appendSlice(info.items);
    std.mem.writeInt(u64, contents.items[size_offset..][0..8], contents.items.len, .big);
    try file.writeAll(contents.items);
}

test "patches across compressed block boundaries and preserves untouched blocks" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    for ([_]bool{ false, true }) |at_end| {
        const source = try tmp.dir.createFile("source", .{ .read = true });
        defer source.close();
        try fixture(source, at_end);
        const expected = try bundle.hash(source);
        const output = try tmp.dir.createFile("output", .{ .read = true });
        defer output.close();
        try bundle.patch(allocator, source, output, expected, &.{.{ .offset = 11, .before = "!!AAA", .after = "12345" }});
        try std.testing.expectEqual(expected, try bundle.hash(source));
        try output.seekTo(0);
        const bytes = try output.readToEndAlloc(allocator, 4096);
        defer allocator.free(bytes);
        try std.testing.expect(std.mem.endsWith(u8, bytes, "hello world12345AAAAAAAAAAAAabcde\x60SOURCE"));
        try std.testing.expectEqual(@as(u64, bytes.len), std.mem.readInt(u64, bytes[30..38], .big));
        try std.testing.expectEqual(@as(u16, 0), std.mem.readInt(u16, bytes[64 + 28 ..][0..2], .big));
        try std.testing.expectEqual(@as(u16, 0), std.mem.readInt(u16, bytes[64 + 38 ..][0..2], .big));
        try std.testing.expectEqual(@as(u16, 2), std.mem.readInt(u16, bytes[64 + 48 ..][0..2], .big));
    }
}

test "wrong source, preimage, patch order and bounds are rejected" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const source = try tmp.dir.createFile("source", .{ .read = true });
    defer source.close();
    try fixture(source, false);
    const expected = try bundle.hash(source);
    const output = try tmp.dir.createFile("output", .{});
    defer output.close();
    try std.testing.expectError(error.UnsupportedGameVersion, bundle.patch(allocator, source, output, [_]u8{0} ** 32, &.{}));
    try std.testing.expectError(error.PatchMismatch, bundle.patch(allocator, source, output, expected, &.{.{ .offset = 2, .before = "x", .after = "y" }}));
    try std.testing.expectError(error.InvalidPatch, bundle.patch(allocator, source, output, expected, &.{.{ .offset = 39, .before = "x", .after = "y" }}));
    try std.testing.expectError(error.InvalidPatch, bundle.patch(allocator, source, output, expected, &.{.{ .offset = 0, .before = "xx", .after = "y" }}));
    try std.testing.expectError(error.InvalidPatch, bundle.patch(allocator, source, output, expected, &.{
        .{ .offset = 2, .before = "l", .after = "y" }, .{ .offset = 1, .before = "e", .after = "y" },
    }));
}

test "truncated metadata and inconsistent block sizes fail without allocation leaks" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const source = try tmp.dir.createFile("source", .{ .read = true });
    defer source.close();
    try fixture(source, false);
    const output = try tmp.dir.createFile("output", .{});
    defer output.close();
    try source.pwriteAll("\xff\xff\xff\xff", 64 + 16);
    try std.testing.expectError(error.InvalidBundle, bundle.patch(allocator, source, output, try bundle.hash(source), &.{}));
    try source.pwriteAll("\x00\x00\x00\x03", 64 + 16);
    try source.pwriteAll("\x00\x00\x00\x08", 64 + 20 + 20 + 4);
    try std.testing.expectError(error.InvalidBundle, bundle.patch(allocator, source, output, try bundle.hash(source), &.{}));
}

test "object patches and type removal share one verified streaming rewrite" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const source = try tmp.dir.createFile("source", .{ .read = true });
    defer source.close();
    var metadata = std.ArrayList(u8).init(allocator);
    defer metadata.deinit();
    const mw = metadata.writer();
    try mw.writeAll("6000.0.78f1\x00");
    try mw.writeInt(i32, 13, .little);
    const type_flag = metadata.items.len;
    try mw.writeByte(1);
    try mw.writeByteNTimes(0, 20);
    try mw.writeByte(0);
    var data = [_]u8{0} ** 112;
    std.mem.writeInt(u32, data[8..12], 22, .big);
    std.mem.writeInt(u32, data[20..24], @intCast(metadata.items.len), .big);
    std.mem.writeInt(u64, data[24..32], data.len, .big);
    std.mem.writeInt(u64, data[32..40], 96, .big);
    @memcpy(data[48..][0..metadata.items.len], metadata.items);
    @memcpy(data[96..], "scene-old-value!");
    var info = std.ArrayList(u8).init(allocator);
    defer info.deinit();
    const iw = info.writer();
    try iw.writeByteNTimes(0, 16);
    try iw.writeInt(u32, 1, .big);
    try iw.writeInt(u32, data.len, .big);
    try iw.writeInt(u32, data.len, .big);
    try iw.writeInt(u16, 0, .big);
    try iw.writeInt(u32, 1, .big);
    try iw.writeInt(u64, 0, .big);
    try iw.writeInt(u64, data.len, .big);
    try iw.writeInt(u32, 4, .big);
    try iw.writeAll("scene\x00");
    var header = std.ArrayList(u8).init(allocator);
    defer header.deinit();
    const hw = header.writer();
    try hw.writeAll("UnityFS\x00");
    try hw.writeInt(u32, 8, .big);
    try hw.writeAll("5.x.x\x006000.0.78f1\x00");
    try hw.writeInt(u64, 64 + info.items.len + data.len, .big);
    try hw.writeInt(u32, @intCast(info.items.len), .big);
    try hw.writeInt(u32, @intCast(info.items.len), .big);
    try hw.writeInt(u32, 0x40, .big);
    try hw.writeByteNTimes(0, 64 - header.items.len);
    try source.writeAll(header.items);
    try source.writeAll(info.items);
    try source.writeAll(&data);
    const expected = try bundle.hash(source);
    const output = try tmp.dir.createFile("output", .{ .read = true });
    defer output.close();
    try bundle.patchAndStripTypes(allocator, source, output, expected, &.{.{ .offset = 102, .before = "old", .after = "new" }});
    try output.seekTo(0);
    const bytes = try output.readToEndAlloc(allocator, 4096);
    defer allocator.free(bytes);
    try std.testing.expectEqual(@as(u8, 0), bytes[64 + info.items.len + 48 + type_flag]);
    try std.testing.expect(std.mem.endsWith(u8, bytes, "scene-new-value!"));
    try std.testing.expectEqual(expected, try bundle.hash(source));
    try std.testing.expectError(error.InvalidPatch, bundle.patchAndStripTypes(allocator, source, output, expected, &.{.{ .offset = 48, .before = "6", .after = "7" }}));
    try std.testing.expectError(error.PatchMismatch, bundle.patchAndStripTypes(allocator, source, output, expected, &.{.{ .offset = 102, .before = "bad", .after = "new" }}));
}
