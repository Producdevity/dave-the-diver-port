const std = @import("std");
const rebuild = @import("rebuild");
const allocator = std.testing.allocator;

fn fixture(file: std.fs.File, at_end: bool) ![32]u8 {
    var info = std.ArrayList(u8).init(allocator);
    defer info.deinit();
    const iw = info.writer();
    try iw.writeByteNTimes(0, 16);
    try iw.writeInt(u32, 3, .big);
    for ([_][3]u32{ .{ 13, 14, 2 }, .{ 20, 10, 3 }, .{ 6, 7, 2 } }) |entry| {
        try iw.writeInt(u32, entry[0], .big);
        try iw.writeInt(u32, entry[1], .big);
        try iw.writeInt(u16, @intCast(entry[2]), .big);
    }
    try iw.writeInt(u32, 3, .big);
    var offset: u64 = 0;
    for ([_][]const u8{ "asset", "append", "texture.resS" }, [_]u64{ 13, 20, 6 }, 0..) |name, size, index| {
        try iw.writeInt(u64, offset, .big);
        try iw.writeInt(u64, size, .big);
        try iw.writeInt(u32, if (index < 2) 4 else 0, .big);
        try iw.writeAll(name);
        try iw.writeByte(0);
        offset += size;
    }
    var data = std.ArrayList(u8).init(allocator);
    defer data.deinit();
    const out = data.writer();
    try out.writeAll("UnityFS\x00");
    try out.writeInt(u32, 8, .big);
    try out.writeAll("5.x.x\x006000.0.78f1\x00");
    try out.writeInt(u64, 0, .big);
    try out.writeInt(u32, @intCast(info.items.len), .big);
    try out.writeInt(u32, @intCast(info.items.len), .big);
    try out.writeInt(u32, if (at_end) 0x2c0 else 0x240, .big);
    try out.writeByteNTimes(0, 64 - data.items.len);
    if (!at_end) {
        try out.writeAll(info.items);
        try out.writeByteNTimes(0, std.mem.alignForward(usize, data.items.len, 16) - data.items.len);
    }
    try out.writeAll("\xd0hello world!!\x1aA\x01\x00\x50abcde\x60SOURCE");
    if (at_end) try out.writeAll(info.items);
    std.mem.writeInt(u64, data.items[30..38], data.items.len, .big);
    try file.writeAll(data.items);
    var digest: [32]u8 = undefined;
    std.crypto.hash.sha2.Sha256.hash(data.items, &digest, .{});
    return digest;
}

test "reconstructed nodes grow, shrink and retain original resource bytes" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    for ([_]bool{ false, true }) |at_end| {
        const input = try tmp.dir.createFile("source", .{ .read = true });
        defer input.close();
        const hash = try fixture(input, at_end);
        var source = try rebuild.Source.open(allocator, input, hash);
        defer source.deinit();
        var original: [39]u8 = undefined;
        try source.readAt(0, &original);
        try std.testing.expectEqualStrings("hello world!!AAAAAAAAAAAAAAAabcdeSOURCE", &original);
        try source.readAt(39, original[0..0]);
        try std.testing.expectError(error.InvalidRange, source.readAt(40, original[0..0]));
        try std.testing.expectError(error.InvalidRange, source.readAt(38, original[0..2]));
        const output = try tmp.dir.createFile("output", .{ .read = true });
        defer output.close();
        const nodes = [_]rebuild.Node{
            .{ .name = "asset", .flags = 4, .parts = &.{ .{ .copy = .{ .offset = 0, .length = 5 } }, .{ .literal = "!" } } },
            .{ .name = "phone-apps", .flags = 4, .parts = &.{ .{ .copy = .{ .offset = 13, .length = 15 } }, .{ .zeros = 131089 }, .{ .literal = "Appendix" }, .{ .copy = .{ .offset = 7, .length = 6 } } } },
            .{ .name = "texture.resS", .flags = 0, .parts = &.{.{ .copy = .{ .offset = 33, .length = 6 } }} },
        };
        try rebuild.rebuild(allocator, &source, output, &nodes);
        try output.seekTo(0);
        var digest = std.crypto.hash.sha2.Sha256.init(.{});
        var buffer: [4096]u8 = undefined;
        while (true) {
            const count = try output.read(&buffer);
            if (count == 0) break;
            digest.update(buffer[0..count]);
        }
        var check = try rebuild.Source.open(allocator, output, digest.finalResult());
        defer check.deinit();
        try std.testing.expectEqual(@as(usize, 3), check.nodes.len);
        try std.testing.expectEqual(@as(u64, 6), check.nodes[0].length);
        try std.testing.expectEqualStrings("phone-apps", check.nodes[1].name);
        try std.testing.expectEqual(@as(u64, 131118), check.nodes[1].length);
        try std.testing.expectEqual(@as(u32, 0), check.nodes[2].flags);
        const bytes = try allocator.alloc(u8, @intCast(check.total));
        defer allocator.free(bytes);
        try check.readAt(0, bytes);
        try std.testing.expectEqualStrings("hello!", bytes[0..6]);
        for (bytes[6..21]) |byte| try std.testing.expectEqual('A', byte);
        for (bytes[21..131110]) |byte| try std.testing.expectEqual(@as(u8, 0), byte);
        try std.testing.expectEqualStrings("Appendixorld!!SOURCE", bytes[131110..]);
        try std.testing.expect((try std.posix.fstat(output.handle)).size < 4096);
        var preserved = try rebuild.Source.open(allocator, input, hash);
        preserved.deinit();
    }
}

test "file ranges stream across bundle blocks and preserve their source" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const input = try tmp.dir.createFile("source", .{ .read = true });
    defer input.close();
    const hash = try fixture(input, false);
    var source = try rebuild.Source.open(allocator, input, hash);
    defer source.deinit();
    const scratch = try tmp.dir.createFile("scratch", .{ .read = true });
    defer scratch.close();
    try scratch.writer().writeByteNTimes('Q', 131090);
    const output = try tmp.dir.createFile("output", .{ .read = true });
    defer output.close();
    const nodes = [_]rebuild.Node{.{ .name = "asset", .flags = 4, .parts = &.{
        .{ .literal = "start" },                     .{ .file = .{ .source = scratch, .offset = 11, .length = 131079 } },
        .{ .copy = .{ .offset = 33, .length = 6 } },
    } }};
    try rebuild.rebuild(allocator, &source, output, &nodes);
    try output.seekTo(0);
    const archive_bytes = try output.reader().readAllAlloc(allocator, 8192);
    defer allocator.free(archive_bytes);
    var digest: [32]u8 = undefined;
    std.crypto.hash.sha2.Sha256.hash(archive_bytes, &digest, .{});
    var check = try rebuild.Source.open(allocator, output, digest);
    defer check.deinit();
    const bytes = try allocator.alloc(u8, @intCast(check.total));
    defer allocator.free(bytes);
    try check.readAt(0, bytes);
    try std.testing.expectEqualStrings("start", bytes[0..5]);
    for (bytes[5..131084]) |byte| try std.testing.expectEqual('Q', byte);
    try std.testing.expectEqualStrings("SOURCE", bytes[131084..]);
    try std.testing.expectEqual(@as(i64, 131090), (try std.posix.fstat(scratch.handle)).size);
}

test "invalid file ranges leave the output empty" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const input = try tmp.dir.createFile("source", .{ .read = true });
    defer input.close();
    const hash = try fixture(input, false);
    var source = try rebuild.Source.open(allocator, input, hash);
    defer source.deinit();
    const scratch = try tmp.dir.createFile("scratch", .{ .read = true });
    defer scratch.close();
    try scratch.writeAll("data");
    const output = try tmp.dir.createFile("output", .{ .read = true });
    defer output.close();
    for ([_][2]u64{ .{ 5, 0 }, .{ 3, 2 }, .{ 0, std.math.maxInt(u64) } }) |range| {
        const nodes = [_]rebuild.Node{.{ .name = "asset", .flags = 4, .parts = &.{.{ .file = .{ .source = scratch, .offset = range[0], .length = range[1] } }} }};
        try std.testing.expectError(error.InvalidRange, rebuild.rebuild(allocator, &source, output, &nodes));
        try std.testing.expectEqual(@as(i64, 0), (try std.posix.fstat(output.handle)).size);
    }
    const alias = [_]rebuild.Node{.{ .name = "asset", .flags = 4, .parts = &.{.{ .file = .{ .source = output, .offset = 0, .length = 0 } }} }};
    try std.testing.expectError(error.InvalidRange, rebuild.rebuild(allocator, &source, output, &alias));
}

test "invalid reconstruction plans fail before writing" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const input = try tmp.dir.createFile("source", .{ .read = true });
    defer input.close();
    const hash = try fixture(input, false);
    try std.testing.expectError(error.UnsupportedGameVersion, rebuild.Source.open(allocator, input, [_]u8{0} ** 32));
    var source = try rebuild.Source.open(allocator, input, hash);
    defer source.deinit();
    const output = try tmp.dir.createFile("output", .{ .read = true });
    defer output.close();
    const valid = rebuild.Node{ .name = "asset", .flags = 4, .parts = &.{.{ .copy = .{ .offset = 0, .length = 39 } }} };
    try std.testing.expectError(error.InvalidBundle, rebuild.rebuild(allocator, &source, input, &.{valid}));
    try std.testing.expectError(error.InvalidBundle, rebuild.rebuild(allocator, &source, output, &.{}));
    try std.testing.expectError(error.InvalidBundle, rebuild.rebuild(allocator, &source, output, &.{ valid, valid }));
    try std.testing.expectError(error.InvalidRange, rebuild.rebuild(allocator, &source, output, &.{.{ .name = "bad", .flags = 4, .parts = &.{.{ .copy = .{ .offset = 38, .length = 2 } }} }}));
    try std.testing.expectError(error.InvalidBundle, rebuild.rebuild(allocator, &source, output, &.{.{ .name = "a\x00b", .flags = 4, .parts = &.{.{ .zeros = 4 }} }}));
    try std.testing.expectError(error.InvalidBundle, rebuild.rebuild(allocator, &source, output, &.{.{ .name = "huge", .flags = 4, .parts = &.{.{ .zeros = 17 * 1024 * 1024 * 1024 }} }}));
    try std.testing.expectEqual(@as(i64, 0), (try std.posix.fstat(output.handle)).size);
    try output.writeAll("occupied");
    try std.testing.expectError(error.InvalidBundle, rebuild.rebuild(allocator, &source, output, &.{valid}));
}
