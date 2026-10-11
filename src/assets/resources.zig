const std = @import("std");

const names = [_][]const u8{ "Resources/unity default resources", "resources.resource", "sharedassets0.resource" };

pub fn prepare(directory: std.fs.Dir) !void {
    // Linux 4.9 lacks statx; create directories and copy files without stat queries.
    var components = try std.fs.path.componentIterator("UnityDataAssetPack/assets/bin/Data/Resources");
    while (components.next()) |component| {
        directory.makeDir(component.path) catch |err| switch (err) {
            error.PathAlreadyExists => {
                var existing = try directory.openDir(component.path, .{ .no_follow = true });
                existing.close();
            },
            else => return err,
        };
    }
    var buffer: [64 * 1024]u8 = undefined;
    for (names) |name| {
        var from_buffer: [128]u8 = undefined;
        var to_buffer: [128]u8 = undefined;
        const from = try std.fmt.bufPrint(&from_buffer, "assets/bin/Data/{s}", .{name});
        const to = try std.fmt.bufPrint(&to_buffer, "UnityDataAssetPack/assets/bin/Data/{s}", .{name});
        const input = try directory.openFile(from, .{});
        defer input.close();
        const output = try directory.createFile(to, .{ .exclusive = true });
        defer output.close();
        while (true) {
            const size = try input.read(&buffer);
            if (size == 0) break;
            try output.writeAll(buffer[0..size]);
        }
    }
}

test "loose resources retain every byte across copy boundaries" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    try tmp.dir.makePath("assets/bin/Data/Resources");
    var data: [131073]u8 = undefined;
    for (&data, 0..) |*byte, index| byte.* = @truncate(index * 17);
    for (names) |name| {
        var path: [128]u8 = undefined;
        const file = try tmp.dir.createFile(try std.fmt.bufPrint(&path, "assets/bin/Data/{s}", .{name}), .{});
        defer file.close();
        try file.writeAll(&data);
    }
    try prepare(tmp.dir);
    for (names) |name| {
        for ([_][]const u8{ "assets/bin/Data", "UnityDataAssetPack/assets/bin/Data" }) |root| {
            var path: [128]u8 = undefined;
            const file = try tmp.dir.openFile(try std.fmt.bufPrint(&path, "{s}/{s}", .{ root, name }), .{});
            defer file.close();
            var copied: [data.len + 1]u8 = undefined;
            const size = try file.readAll(&copied);
            try std.testing.expectEqualSlices(u8, &data, copied[0..size]);
        }
    }
    try std.testing.expectError(error.PathAlreadyExists, prepare(tmp.dir));
}
