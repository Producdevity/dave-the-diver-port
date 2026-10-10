const std = @import("std");
const bundle = @import("bundle");
const allocator = std.testing.allocator;

fn unpack(file: std.fs.File, output: []u8) !void {
    try file.seekTo(0);
    var header: [64]u8 = undefined;
    try file.reader().readNoEof(&header);
    const info_size = std.mem.readInt(u32, header[38..42], .big);
    const info = try allocator.alloc(u8, info_size);
    defer allocator.free(info);
    try file.reader().readNoEof(info);
    if (std.mem.readInt(u32, header[46..50], .big) & 0x200 != 0)
        try file.seekTo(std.mem.alignForward(u64, 64 + info_size, 16));
    const count = std.mem.readInt(u32, info[16..20], .big);
    var at: usize = 0;
    for (0..count) |index| {
        const entry = info[20 + index * 10 ..][0..10];
        const raw = std.mem.readInt(u32, entry[0..4], .big);
        const size = std.mem.readInt(u32, entry[4..8], .big);
        const compressed = try allocator.alloc(u8, size);
        defer allocator.free(compressed);
        try file.reader().readNoEof(compressed);
        if (std.mem.readInt(u16, entry[8..10], .big) & 63 == 0)
            @memcpy(output[at..][0..raw], compressed)
        else
            try bundle.decodeBlock(compressed, output[at..][0..raw], std.mem.readInt(u16, entry[8..10], .big));
        at += raw;
    }
    try std.testing.expectEqual(output.len, at);
}

fn rawFixture(file: std.fs.File, data: []const u8) !usize {
    var info = std.ArrayList(u8).init(allocator);
    defer info.deinit();
    const iw = info.writer();
    try iw.writeByteNTimes(0, 16);
    try iw.writeInt(u32, 3, .big);
    for ([_]usize{ 13, 17, data.len - 30 }) |count| {
        try iw.writeInt(u32, @intCast(count), .big);
        try iw.writeInt(u32, @intCast(count), .big);
        try iw.writeInt(u16, 0, .big);
    }
    try iw.writeInt(u32, 1, .big);
    try iw.writeInt(u64, 0, .big);
    try iw.writeInt(u64, data.len, .big);
    try iw.writeInt(u32, 4, .big);
    try iw.writeAll("test\x00");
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
    try file.writeAll(header.items);
    try file.writeAll(info.items);
    try file.writeAll(data);
    return 64 + info.items.len;
}

test "font export preserves bytes, object tail and other objects across block boundaries" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    var data = [_]u8{0x77} ** 64;
    std.mem.writeInt(u32, data[0..4], 36, .little);
    std.mem.writeInt(u32, data[16..20], 11, .little);
    @memcpy(data[20..31], "fontdataXYZ");
    @memcpy(data[32..48], "0123456789ABCDEF");
    const source = try tmp.dir.createFile("source", .{ .read = true });
    defer source.close();
    _ = try rawFixture(source, &data);
    const expected = try bundle.hash(source);
    const output = try tmp.dir.createFile("output", .{ .read = true });
    defer output.close();
    var digest: [32]u8 = undefined;
    std.crypto.hash.sha2.Sha256.hash("fontdataXYZ", &digest, .{});
    const font = bundle.Font{ .data = 20, .length = 11, .size_offset = 0, .original_size = 36, .tail = 16, .digest = digest };
    try bundle.streamFonts(allocator, source, output, expected, &.{}, &.{font}, tmp.dir);
    var bytes: [64]u8 = undefined;
    try unpack(output, &bytes);
    try std.testing.expectEqual(@as(u32, 24), std.mem.readInt(u32, bytes[0..4], .little));
    try std.testing.expectEqualSlices(u8, data[4..16], bytes[4..16]);
    try std.testing.expectEqual(@as(u32, 0), std.mem.readInt(u32, bytes[16..20], .little));
    try std.testing.expectEqualSlices(u8, data[32..48], bytes[20..36]);
    try std.testing.expectEqualSlices(u8, data[36..], bytes[36..]);
    var name: [69]u8 = undefined;
    const exported = try tmp.dir.openFile(try std.fmt.bufPrint(&name, "{s}.font", .{std.fmt.bytesToHex(digest, .lower)}), .{});
    defer exported.close();
    try std.testing.expectEqual(digest, try bundle.hash(exported));
    try std.testing.expectEqual(expected, try bundle.hash(source));
    try output.seekTo(0);
    try bundle.streamFonts(allocator, source, output, expected, &.{}, &.{font}, tmp.dir);
    const damaged = try tmp.dir.createFile(&name, .{});
    defer damaged.close();
    try damaged.writeAll("damaged");
    try std.testing.expectError(error.InvalidFont, bundle.streamFonts(allocator, source, output, expected, &.{}, &.{font}, tmp.dir));
}

test "smaller objects retain selected fields without moving surrounding objects" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    var data: [64]u8 = undefined;
    for (&data, 0..) |*value, index| value.* = @intCast(index);
    std.mem.writeInt(u32, data[0..4], 32, .little);
    const source = try tmp.dir.createFile("source", .{ .read = true });
    defer source.close();
    _ = try rawFixture(source, &data);
    const expected = try bundle.hash(source);
    const output = try tmp.dir.createFile("output", .{ .read = true });
    defer output.close();
    const parts = [_]bundle.Part{
        .{ .copy = .{ .offset = 0, .length = 8 } },
        .{ .literal = "new" },
        .{ .copy = .{ .offset = 24, .length = 8 } },
    };
    const object = bundle.ObjectEdit{ .data = 12, .size_offset = 0, .original_size = 32, .parts = &parts };
    try bundle.streamFontsAndObjects(allocator, source, output, expected, &.{}, tmp.dir, &.{object});
    var bytes: [64]u8 = undefined;
    try unpack(output, &bytes);
    try std.testing.expectEqual(@as(u32, 19), std.mem.readInt(u32, bytes[0..4], .little));
    try std.testing.expectEqualSlices(u8, data[4..20], bytes[4..20]);
    try std.testing.expectEqualStrings("new", bytes[20..23]);
    try std.testing.expectEqualSlices(u8, data[36..44], bytes[23..31]);
    try std.testing.expectEqualSlices(u8, &([_]u8{0} ** 13), bytes[31..44]);
    try std.testing.expectEqualSlices(u8, data[44..], bytes[44..]);
    try std.testing.expectEqual(expected, try bundle.hash(source));
    var invalid = object;
    invalid.parts = &.{.{ .copy = .{ .offset = 31, .length = 2 } }};
    try std.testing.expectError(error.InvalidObjectEdit, bundle.streamFontsAndObjects(allocator, source, output, expected, &.{}, tmp.dir, &.{invalid}));
    invalid.parts = &.{.{ .literal = &([_]u8{0} ** 33) }};
    try std.testing.expectError(error.InvalidObjectEdit, bundle.streamFontsAndObjects(allocator, source, output, expected, &.{}, tmp.dir, &.{invalid}));
}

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
        var raw: [39]u8 = undefined;
        try unpack(output, &raw);
        try std.testing.expectEqualStrings("hello world12345AAAAAAAAAAAAabcdeSOURCE", &raw);
        try std.testing.expect(std.mem.endsWith(u8, bytes, "\x60SOURCE"));
        try std.testing.expectEqual(@as(u64, bytes.len), std.mem.readInt(u64, bytes[30..38], .big));
        try std.testing.expectEqual(@as(u16, 0), std.mem.readInt(u16, bytes[64 + 28 ..][0..2], .big));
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
    var rebuilt: [data.len]u8 = undefined;
    try unpack(output, &rebuilt);
    try std.testing.expectEqual(@as(u8, 0), rebuilt[48 + type_flag]);
    try std.testing.expect(std.mem.endsWith(u8, &rebuilt, "scene-new-value!"));
    try std.testing.expectEqual(expected, try bundle.hash(source));
    try std.testing.expectError(error.InvalidPatch, bundle.patchAndStripTypes(allocator, source, output, expected, &.{.{ .offset = 48, .before = "6", .after = "7" }}));
    try std.testing.expectError(error.PatchMismatch, bundle.patchAndStripTypes(allocator, source, output, expected, &.{.{ .offset = 102, .before = "bad", .after = "new" }}));
}
