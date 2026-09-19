const std = @import("std");
const bundle = @import("bundle.zig");

pub fn prepare(directory: std.fs.Dir) !void {
    const path = "assets/bin/Data/data.unity3d";
    const source = try directory.openFile(path, .{});
    defer source.close();
    const output = try directory.createFile(path ++ ".patch", .{ .exclusive = true });
    defer output.close();
    errdefer directory.deleteFile(path ++ ".patch") catch {};
    try bundle.patch(std.heap.page_allocator, source, output, core_hash, &core_changes);
    try directory.rename(path ++ ".patch", path);
    // Unity resolves loose resources against the active data pack after startup.
    const resources = [_][]const u8{ "Resources/unity default resources", "resources.resource", "sharedassets0.resource" };
    try directory.makePath("UnityDataAssetPack/assets/bin/Data/Resources");
    for (resources) |name| {
        var from_buffer: [128]u8 = undefined;
        var to_buffer: [128]u8 = undefined;
        const from = try std.fmt.bufPrint(&from_buffer, "assets/bin/Data/{s}", .{name});
        const to = try std.fmt.bufPrint(&to_buffer, "UnityDataAssetPack/assets/bin/Data/{s}", .{name});
        try directory.copyFile(from, directory, to, .{});
    }
}

// Android 1.0.35: GLES3 first, one mip level skipped, 4 MiB upload buffer.
const core_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "1014df7c7f473729c485a45a06d93b3add91f07ffedc171d57eb8d1907d92dc9") catch unreachable;
    break :hash bytes;
};
const core_changes = [_]bundle.Change{
    .{ .offset = 769112, .before = "\x15\x00\x00\x00", .after = "\x0b\x00\x00\x00" },
    .{ .offset = 769116, .before = "\x0b\x00\x00\x00", .after = "\x15\x00\x00\x00" },
    .{ .offset = 769196, .before = "\x00\x00\x00\x00", .after = "\x01\x00\x00\x00" },
    .{ .offset = 769272, .before = "\x20\x00\x00\x00", .after = "\x04\x00\x00\x00" },
};
