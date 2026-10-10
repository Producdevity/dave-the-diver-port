const std = @import("std");
const strings = @import("catalogue_strings");

test "catalogue strings preserve linked paths and reject invalid encodings and cycles" {
    var temporary = std.testing.tmpDir(.{});
    defer temporary.cleanup();
    const file = try temporary.dir.createFile("catalogue", .{ .read = true });
    defer file.close();
    var bytes = [_]u8{0} ** 160;
    std.mem.writeInt(u32, bytes[36..40], 6, .little);
    @memcpy(bytes[40..46], "Assets");
    std.mem.writeInt(u32, bytes[52..56], 8, .little);
    @memcpy(bytes[56..64], "F\x00i\x00s\x00h\x00");
    std.mem.writeInt(u32, bytes[80..84], 40, .little);
    std.mem.writeInt(u32, bytes[84..88], 0xffffffff, .little);
    std.mem.writeInt(u32, bytes[88..92], 0x80000000 | 56, .little);
    std.mem.writeInt(u32, bytes[92..96], 80, .little);
    try file.writeAll(&bytes);
    var output: [128]u8 = undefined;
    try std.testing.expectEqualStrings("Assets/Fish", try strings.read(file, 0x40000000 | 88, &output));
    try std.testing.expectEqualStrings("Assets", try strings.read(file, 40, &output));
    try std.testing.expectError(error.InvalidCatalogue, strings.read(file, 40, output[0..5]));
    bytes[57] = 1;
    try file.pwriteAll(&bytes, 0);
    try std.testing.expectError(error.InvalidCatalogue, strings.read(file, 0x40000000 | 88, &output));
    bytes[57] = 0;
    std.mem.writeInt(u32, bytes[84..88], 0x40000000 | 88, .little);
    try file.pwriteAll(&bytes, 0);
    try std.testing.expectError(error.InvalidCatalogue, strings.read(file, 0x40000000 | 88, &output));
    std.mem.writeInt(u32, bytes[36..40], 200, .little);
    try file.pwriteAll(&bytes, 0);
    try std.testing.expectError(error.InvalidCatalogue, strings.read(file, 40, &output));
}
