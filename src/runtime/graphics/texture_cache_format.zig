const std = @import("std");

pub const directory = "texture-cache";
pub const index_name = "half.index";
pub const data_name = "half.astc";
pub const magic = "DDTEXH01";
pub const quarter_index_name = "quarter.index";
pub const quarter_data_name = "quarter.astc";
pub const quarter_magic = "DDTEXQ01";

/// A half-resolution replacement for one streamed ASTC texture, keyed by the XXH64 of Unity's upload.
pub const Entry = extern struct {
    hash: u64,
    offset: u64,
    size: u32,
    width: u16,
    height: u16,
    block: u8,
    srgb: u8,
    reserved: [6]u8 = [_]u8{0} ** 6,
};

comptime {
    std.debug.assert(@sizeOf(Entry) == 32);
}

pub fn imageSize(width: u32, height: u32, block: u32) u64 {
    return @as(u64, (width + block - 1) / block) * ((height + block - 1) / block) * 16;
}

pub fn halfSize(entry: Entry) u64 {
    return imageSize(entry.width / 2, entry.height / 2, entry.block);
}

pub fn quarterSize(entry: Entry) u64 {
    return imageSize(entry.width / 4, entry.height / 4, entry.block);
}

pub fn find(entries: []const Entry, hash: u64) ?*const Entry {
    var low: usize = 0;
    var high = entries.len;
    while (low < high) {
        const mid = low + (high - low) / 2;
        if (entries[mid].hash < hash) low = mid + 1 else high = mid;
    }
    return if (low < entries.len and entries[low].hash == hash) &entries[low] else null;
}

/// Square ASTC block size for the GLES internal format, with its sRGB flag.
pub fn glBlock(format: u32) ?struct { block: u8, srgb: bool } {
    const srgb = format >= 0x93D0 and format <= 0x93DD;
    if (!srgb and (format < 0x93B0 or format > 0x93BD)) return null;
    return switch (format & 0xf) {
        0 => .{ .block = 4, .srgb = srgb },
        4 => .{ .block = 6, .srgb = srgb },
        7 => .{ .block = 8, .srgb = srgb },
        else => null,
    };
}

test "index lookup and sizes" {
    const entries = [_]Entry{
        .{ .hash = 3, .offset = 0, .size = 16, .width = 8, .height = 8, .block = 4, .srgb = 1 },
        .{ .hash = 9, .offset = 16, .size = 16, .width = 12, .height = 12, .block = 6, .srgb = 0 },
    };
    try std.testing.expectEqual(@as(u64, 16), find(&entries, 9).?.offset);
    try std.testing.expect(find(&entries, 4) == null);
    try std.testing.expectEqual(@as(u64, 16), halfSize(entries[1]));
    try std.testing.expectEqual(@as(u64, 7744), quarterSize(.{ .hash = 1, .offset = 0, .size = 0, .width = 512, .height = 512, .block = 6, .srgb = 1 }));
    try std.testing.expectEqual(@as(u64, 935712), imageSize(2048, 1024, 6));
    try std.testing.expectEqual(@as(u8, 6), glBlock(0x93D4).?.block);
    try std.testing.expect(glBlock(0x93B4).?.srgb == false);
    try std.testing.expect(glBlock(0x93B1) == null);
}
