const std = @import("std");
const bundle = @import("bundle.zig");

pub const name = "cb637bdf36d18d101e3d9a5ebca3751a.bundle";
pub const source_hash = decodeHash("50eb06c81ddf4adedbeba8a1875363606f6fd690024cbc6ed09462504df0525b");
pub const catalogue_hash = decodeHash("99d9f1ef00611bd80c69599f38e1fc801fe1df8f009a364bd69dce5276424f27");

fn decodeHash(comptime hex: []const u8) [32]u8 {
    var value: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&value, hex) catch unreachable;
    return value;
}

pub fn prepare(directory: std.fs.Dir) !void {
    const path = "assets/aa/Android/" ++ name;
    const input = try directory.openFile(path, .{});
    defer input.close();
    const output = try directory.createFile(path ++ ".patch", .{ .exclusive = true });
    defer output.close();
    errdefer directory.deleteFile(path ++ ".patch") catch {};
    try bundle.patchAndStripTypes(std.heap.page_allocator, input, output, source_hash, &changes);
    try directory.rename(path ++ ".patch", path);

    const catalogue = "assets/aa/catalog.bin";
    const cat_input = try directory.openFile(catalogue, .{});
    defer cat_input.close();
    const cat_output = try directory.createFile(catalogue ++ ".patch", .{ .exclusive = true });
    defer cat_output.close();
    errdefer directory.deleteFile(catalogue ++ ".patch") catch {};
    try replaceSceneDependencies(cat_input, cat_output, catalogue_hash, &scene_dependencies);
    const aliases = @import("catalogue_aliases.zig");
    try aliases.append(std.heap.page_allocator, cat_input, cat_output);
    try directory.rename(catalogue ++ ".patch", catalogue);
}

fn replaceDependencies(source: std.fs.File, output: std.fs.File, expected: [32]u8, location: u64, count: usize, kept: []const u32) !void {
    try replaceSceneDependencies(source, output, expected, &.{.{ .location = location, .count = count, .kept = kept }});
}

const DependencySelection = struct { location: u64, count: usize, kept: []const u32 };

fn replaceSceneDependencies(source: std.fs.File, output: std.fs.File, expected: [32]u8, selections: []const DependencySelection) !void {
    if (!std.mem.eql(u8, &try bundle.hash(source), &expected)) return error.UnsupportedGameVersion;
    const size: u64 = @intCast((try std.posix.fstat(source.handle)).size);
    if (selections.len == 0 or selections.len > 32) return error.InvalidCatalogue;
    for (selections, 0..) |selection, index| {
        for (selections[0..index]) |previous| {
            if (previous.location == selection.location) return error.InvalidCatalogue;
        }
        try validateDependencies(source, size, selection);
    }
    try source.seekTo(0);
    var buffer: [64 * 1024]u8 = undefined;
    var copied: u64 = 0;
    while (true) {
        const n = try source.read(&buffer);
        if (n == 0) break;
        copied += n;
        try output.writeAll(buffer[0..n]);
    }
    if (copied != size) return error.InvalidCatalogue;
    var end = size;
    for (selections) |selection| {
        try output.seekTo(end);
        const aligned = std.mem.alignForward(u64, end, 4);
        try output.writer().writeByteNTimes(0, @intCast(aligned - end));
        try output.writer().writeInt(u32, @intCast(selection.kept.len * 4), .little);
        for (selection.kept) |value| try output.writer().writeInt(u32, value, .little);
        end = aligned + 4 + selection.kept.len * 4;
        try output.seekTo(selection.location + 12);
        try output.writer().writeInt(u32, @intCast(aligned + 4), .little);
    }
}

fn validateDependencies(source: std.fs.File, size: u64, selection: DependencySelection) !void {
    const location = selection.location;
    const count = selection.count;
    const kept = selection.kept;
    if (size > 32 * 1024 * 1024 or size < 28 or location > size - 28 or count > 1024 or kept.len == 0 or kept.len > count)
        return error.InvalidCatalogue;
    var pointer: [4]u8 = undefined;
    try source.seekTo(location + 12);
    try source.reader().readNoEof(&pointer);
    const at = std.mem.readInt(u32, &pointer, .little);
    if (at < 4 or at > size or count * 4 > size - at) return error.InvalidCatalogue;
    try source.seekTo(at - 4);
    try source.reader().readNoEof(&pointer);
    if (std.mem.readInt(u32, &pointer, .little) != count * 4) return error.InvalidCatalogue;
    var original: [4096]u8 = undefined;
    try source.reader().readNoEof(original[0 .. count * 4]);
    if (kept[0] != std.mem.readInt(u32, original[0..4], .little)) return error.InvalidCatalogue;
    for (kept, 0..) |value, index| {
        if (value > size - 28 or std.mem.indexOfScalar(u32, kept[0..index], value) != null)
            return error.InvalidCatalogue;
        var found = false;
        for (0..count) |i| found = found or std.mem.readInt(u32, original[i * 4 ..][0..4], .little) == value;
        if (!found) return error.InvalidCatalogue;
    }
}

// Android 1.0.35: the addressable event prefab loads by key when its mission selects it.
pub const changes = [_]bundle.Change{
    .{ .offset = 120316, .before = "\x0b\x00\x00\x00\x9f\x6b\xa4\x7b\xa4\xb1\x7f\xb7", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
    .{ .offset = 120364, .before = "\x0b\x00\x00\x00\xe2\xd8\x1f\x8c\x07\x39\x2f\x13", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
    .{ .offset = 120376, .before = "\x0b\x00\x00\x00\x07\xd0\xa8\xea\x16\x58\x98\x2b", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
    .{ .offset = 120388, .before = "\x0b\x00\x00\x00\x9d\x8e\x8d\x8c\xa7\x5a\xb3\x33", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
    .{ .offset = 120424, .before = "\x0b\x00\x00\x00\xd0\xa0\x93\x07\xf2\xb1\x8a\x7c", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
    .{ .offset = 120640, .before = "\x12\x00\x00\x00\xbe\xb6\xee\x66\x25\x82\xed\xaf", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
    .{ .offset = 120676, .before = "\x12\x00\x00\x00\xa3\xa1\x30\x02\x5c\x4d\xd8\x23", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
    .{ .offset = 120736, .before = "\x14\x00\x00\x00\x99\x17\xe1\xa5\x4c\xc1\x57\x34", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
    .{ .offset = 120748, .before = "\x14\x00\x00\x00\x8e\xc2\x93\xb8\xdb\x3c\x2d\x61", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
    .{ .offset = 121324, .before = "\x1d\x00\x00\x00\x2b\x53\xc1\x09\xf8\xea\x39\xcc", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
    .{ .offset = 121900, .before = "\x29\x00\x00\x00\xda\x2f\xcd\x63\xce\x05\xf4\x87", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
    .{ .offset = 122476, .before = "\x30\x00\x00\x00\x2d\xc4\x9a\xb5\x25\x22\x24\x21", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
    .{ .offset = 122656, .before = "\x33\x00\x00\x00\xb8\xfe\x0d\x31\x81\xd5\x2e\xc8", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
    .{ .offset = 122668, .before = "\x33\x00\x00\x00\xb8\xfe\xd2\x59\xbd\x2a\x92\xe5", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
    .{ .offset = 123136, .before = "\x3c\x00\x00\x00\xb8\x33\xb7\x70\xe6\x49\x61\xfc", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
    .{ .offset = 5188052, .before = "\x2e\x00\x00\x00\xb8\xfe\x0d\x31\x81\xd5\x2e\xc8", .after = "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" },
};

const scene_dependencies = [_]DependencySelection{
    .{ .location = 6038579, .count = 542, .kept = &dependencies },
    .{ .location = 6374886, .count = 380, .kept = &title_dependencies },
    .{ .location = 6224374, .count = 380, .kept = &restaurant_dependencies },
};

const title_dependencies = [_]u32{
    1519145, 925255,  1376840, 1004914, 1177785, 1351572, 1197660, 1552535,
    1408958, 1189710, 1412774, 994738,  1104766, 1150596, 1360463, 1340919,
    1148968, 1501496, 1526777, 1019860, 1487345, 1490048, 1239159, 1096021,
    985039,  1413569, 1534727,
};

const restaurant_dependencies = [_]u32{
    1519145, 1187643, 925255,  1376840, 1289085, 1004914, 1177785, 939406,
    1351572, 1197660, 1109377, 1552535, 1408958, 1277637, 1496408, 1189710,
    977566,  1033375, 1492592, 1412774, 994738,  1104766, 1230096, 1150596,
    1360463, 1193049, 995692,  920008,  955783,  1198932, 1198614, 1262373,
    1426925, 941473,  1371275, 1013977, 1340919, 961825,  1116532, 1030036,
    1123687, 1047844, 926845,  1345212, 1275411, 1150081, 1148968, 1441712,
    1261260, 1033216, 1248540, 1402757, 1501496, 1484165, 950695,  1396715,
    973591,  1249653, 1045141, 1019065, 1526777, 1403870, 1117645, 1153299,
    1113352, 1160136, 1266984, 1234389,
};

const dependencies = [_]u32{
    1418021, 1496408, 1322157, 1076623, 925255,  926845,  1187643, 1376840,
    1177785, 1121620, 976612,  1133545, 995692,  1412138, 1117645, 1197660,
    1410230, 1552535, 1408958, 1022404, 1004914, 948151,  1091569, 1037032,
    1475420, 1113193, 1419452, 1488617, 1340919, 1261419, 1161408, 961825,
    1189710, 932728,  982654,  1021291, 1094749, 1404983, 1305939, 1148968,
    1492592, 1528208, 992035,  1470650, 1261260, 1114147, 1501496, 1412774,
    950695,  994738,  1396715, 1105720, 1104766, 1480985, 1170312, 1019065,
    1238364, 1351572, 1150596, 1360463, 1005550, 1289085, 1029400, 1437896,
    1214355, 1265871, 1502609, 1243452, 1526777, 1195116, 1016521, 1169040,
    1017316, 1369526, 1153299, 1547129, 1402439, 1290834, 1162998, 934636,
    1059133, 1190982, 1468265, 1094431, 950536,  1335990, 1013341, 977566,
    1229619, 1501655, 1039576, 1263645, 1281294, 1161249, 1430741,
};

test "scene dependency pruning preserves the source and unrelated catalogue bytes" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const input = try tmp.dir.createFile("source", .{ .read = true });
    defer input.close();
    var bytes = [_]u8{0} ** 192;
    std.mem.writeInt(u32, bytes[44..48], 68, .little);
    std.mem.writeInt(u32, bytes[64..68], 12, .little);
    for ([_]u32{ 100, 128, 156 }, 0..) |value, index|
        std.mem.writeInt(u32, bytes[68 + index * 4 ..][0..4], value, .little);
    try input.writeAll(&bytes);
    const expected = try bundle.hash(input);
    const output = try tmp.dir.createFile("output", .{ .read = true });
    defer output.close();
    try replaceDependencies(input, output, expected, 32, 3, &.{ 100, 156 });
    try output.seekTo(0);
    var result: [204]u8 = undefined;
    try output.reader().readNoEof(&result);
    try std.testing.expectEqual(@as(u32, 196), std.mem.readInt(u32, result[44..48], .little));
    try std.testing.expectEqual(@as(u32, 8), std.mem.readInt(u32, result[192..196], .little));
    try std.testing.expectEqual(@as(u32, 100), std.mem.readInt(u32, result[196..200], .little));
    try std.testing.expectEqual(@as(u32, 156), std.mem.readInt(u32, result[200..204], .little));
    @memcpy(result[44..48], bytes[44..48]);
    try std.testing.expectEqualSlices(u8, &bytes, result[0..192]);
    try std.testing.expectEqual(expected, try bundle.hash(input));
    try std.testing.expectError(error.InvalidCatalogue, replaceDependencies(input, output, expected, 32, 3, &.{ 100, 100 }));
    try std.testing.expectError(error.InvalidCatalogue, replaceDependencies(input, output, expected, 32, 3, &.{156}));
    try std.testing.expectError(error.InvalidCatalogue, replaceDependencies(input, output, expected, 32, 3, &.{ 100, 132 }));
    try std.testing.expectError(error.InvalidCatalogue, replaceDependencies(input, output, expected, 32, 3, &.{ 100, 189 }));
    try std.testing.expectError(error.InvalidCatalogue, replaceDependencies(input, output, expected, 32, 2, &.{100}));
    try std.testing.expectError(error.InvalidCatalogue, replaceDependencies(input, output, expected, 166, 3, &.{100}));
    try std.testing.expectError(error.UnsupportedGameVersion, replaceDependencies(input, output, [_]u8{0} ** 32, 32, 3, &.{100}));
}

test "scene dependency selections are validated before writing and remain separate" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    const input = try tmp.dir.createFile("source", .{ .read = true });
    defer input.close();
    var bytes = [_]u8{0} ** 256;
    std.mem.writeInt(u32, bytes[44..48], 196, .little);
    std.mem.writeInt(u32, bytes[108..112], 212, .little);
    std.mem.writeInt(u32, bytes[192..196], 12, .little);
    std.mem.writeInt(u32, bytes[208..212], 8, .little);
    for ([_]u32{ 128, 156, 184 }, 0..) |value, index|
        std.mem.writeInt(u32, bytes[196 + index * 4 ..][0..4], value, .little);
    for ([_]u32{ 156, 184 }, 0..) |value, index|
        std.mem.writeInt(u32, bytes[212 + index * 4 ..][0..4], value, .little);
    try input.writeAll(&bytes);
    const expected = try bundle.hash(input);
    const output = try tmp.dir.createFile("output", .{ .read = true });
    defer output.close();
    const first = DependencySelection{ .location = 32, .count = 3, .kept = &.{ 128, 184 } };
    try std.testing.expectError(error.InvalidCatalogue, replaceSceneDependencies(input, output, expected, &.{ first, .{ .location = 96, .count = 2, .kept = &.{128} } }));
    try std.testing.expectError(error.InvalidCatalogue, replaceSceneDependencies(input, output, expected, &.{ first, first }));
    try std.testing.expectEqual(@as(u64, 0), (try output.stat()).size);
    try replaceSceneDependencies(input, output, expected, &.{ first, .{ .location = 96, .count = 2, .kept = &.{156} } });
    try output.seekTo(0);
    var result: [276]u8 = undefined;
    try output.reader().readNoEof(&result);
    try std.testing.expectEqual(@as(u32, 260), std.mem.readInt(u32, result[44..48], .little));
    try std.testing.expectEqual(@as(u32, 272), std.mem.readInt(u32, result[108..112], .little));
    const appended = [_]u32{ 8, 128, 184, 4, 156 };
    for (appended, 0..) |value, index|
        try std.testing.expectEqual(value, std.mem.readInt(u32, result[256 + index * 4 ..][0..4], .little));
    @memcpy(result[44..48], bytes[44..48]);
    @memcpy(result[108..112], bytes[108..112]);
    try std.testing.expectEqualSlices(u8, &bytes, result[0..256]);
    try std.testing.expectEqual(expected, try bundle.hash(input));
}
