const std = @import("std");
const bundle = @import("bundle.zig");

const Patch = struct { offset: u64, before: [4]u8, after: [4]u8 = nop.* };
const nop = "\x1f\x20\x03\xd5";
const phone_labels = [_]Patch{
    .{ .offset = 119372696, .before = .{ 0x10, 0xc8, 0x52, 0x95 } },
    .{ .offset = 134841196, .before = .{ 0x1b, 0xc6, 0x17, 0x95 } },
    .{ .offset = 134843160, .before = .{ 0x30, 0xc4, 0x17, 0x95 } },
};
const title_controls = [_]Patch{
    // The title's SelectItem shortcut opens mobile News through Android WebView.
    .{ .offset = 107504436, .before = .{ 0x00, 0x04, 0x00, 0x36 }, .after = .{ 0x20, 0x00, 0x00, 0x14 } },
    // SideButtonGroup.Awake enables mobile News, DLC and Discord buttons.
    .{ .offset = 114652204, .before = .{ 0x21, 0x00, 0x80, 0x52 }, .after = .{ 0x01, 0x00, 0x80, 0x52 } },
    .{ .offset = 114652236, .before = .{ 0x21, 0x00, 0x80, 0x52 }, .after = .{ 0x01, 0x00, 0x80, 0x52 } },
    .{ .offset = 114652268, .before = .{ 0x21, 0x00, 0x80, 0x52 }, .after = .{ 0x01, 0x00, 0x80, 0x52 } },
    // The title's independent Discord hold shortcut requires Android WebView.
    .{ .offset = 114727368, .before = .{ 0xfe, 0x0f, 0x1e, 0xf8 }, .after = .{ 0xc0, 0x03, 0x5f, 0xd6 } },
    .{ .offset = 114727736, .before = .{ 0xfe, 0x57, 0xbe, 0xa9 }, .after = .{ 0xc0, 0x03, 0x5f, 0xd6 } },
};
const source_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "9c4bbb9410f43a7d0fa9d02cd30adec449c3d6d602c17799b752a501cd8b2d9b") catch unreachable;
    break :hash bytes;
};

pub fn prepare(directory: std.fs.Dir) !void {
    const file = try directory.openFile("lib/arm64-v8a/libil2cpp.so", .{ .mode = .read_write });
    defer file.close();
    // RequestInstall and both shared SetData paths reset the app label rectangle.
    try apply(file, source_hash, &(phone_labels ++ title_controls));
}

fn apply(file: std.fs.File, expected: [32]u8, patches: []const Patch) !void {
    if (!std.mem.eql(u8, &try bundle.hash(file), &expected)) return error.UnsupportedGameVersion;
    for (patches) |patch| {
        var bytes: [4]u8 = undefined;
        if (try file.preadAll(&bytes, patch.offset) != bytes.len or
            !std.mem.eql(u8, &bytes, &patch.before)) return error.PatchMismatch;
    }
    for (patches) |patch| try file.pwriteAll(&patch.after, patch.offset);
    try file.sync();
}

test "unsupported library is unchanged" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const file = try tmp.dir.createFile("library", .{ .read = true });
    defer file.close();
    try file.writeAll("original");
    try std.testing.expectError(error.UnsupportedGameVersion, apply(file, [_]u8{0} ** 32, &phone_labels));
    var bytes: [8]u8 = undefined;
    try std.testing.expectEqual(@as(usize, 8), try file.preadAll(&bytes, 0));
    try std.testing.expectEqualStrings("original", &bytes);
}

test "all preimages are checked before any instruction is written" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const file = try tmp.dir.createFile("library", .{ .read = true });
    defer file.close();
    try file.writeAll("original");
    const patches = [_]Patch{
        .{ .offset = 0, .before = .{ 'o', 'r', 'i', 'g' } },
        .{ .offset = 4, .before = .{ 'x', 'x', 'x', 'x' } },
    };
    try std.testing.expectError(error.PatchMismatch, apply(file, try bundle.hash(file), &patches));
    var bytes: [8]u8 = undefined;
    try std.testing.expectEqual(@as(usize, 8), try file.preadAll(&bytes, 0));
    try std.testing.expectEqualStrings("original", &bytes);
}

test "custom instructions preserve the surrounding bytes" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const file = try tmp.dir.createFile("library", .{ .read = true });
    defer file.close();
    try file.writeAll("before!!after!!!");
    const patches = [_]Patch{.{ .offset = 4, .before = .{ 'r', 'e', '!', '!' }, .after = .{ 'k', 'e', 'e', 'p' } }};
    try apply(file, try bundle.hash(file), &patches);
    var bytes: [16]u8 = undefined;
    try std.testing.expectEqual(@as(usize, 16), try file.preadAll(&bytes, 0));
    try std.testing.expectEqualStrings("befokeepafter!!!", &bytes);
}
