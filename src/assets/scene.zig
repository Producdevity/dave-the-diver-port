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
    try prepareCatalogue(cat_input, cat_output);
    try directory.rename(catalogue ++ ".patch", catalogue);
}

pub fn prepareCatalogue(input: std.fs.File, output: std.fs.File) !void {
    try @import("catalogue_dependencies.zig").prepare(input, output, catalogue_hash);
    try @import("catalogue_aliases.zig").append(std.heap.page_allocator, input, output);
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
