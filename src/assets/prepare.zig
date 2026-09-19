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
