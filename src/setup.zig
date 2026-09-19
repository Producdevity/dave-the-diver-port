const std = @import("std");
const elf = @import("runtime/elf.zig");
const assets = @import("assets/prepare.zig");

pub fn main() void {
    prepare() catch |err| {
        std.io.getStdOut().writer().print("Asset setup failed: {s}\n", .{@errorName(err)}) catch {};
        std.process.exit(1);
    };
}

fn prepare() !void {
    const allocator = std.heap.page_allocator;
    const args = try std.process.argsAlloc(allocator);
    defer std.process.argsFree(allocator, args);
    if (args.len != 3) {
        try std.io.getStdOut().writeAll("Usage: dave-setup <apk-directory> <new-output-directory>\n");
        return error.InvalidArguments;
    }
    var source = try std.fs.cwd().openDir(args[1], .{ .iterate = true });
    defer source.close();
    // Never merge into an existing installation or leave partial output on failure.
    try std.fs.cwd().makeDir(args[2]);
    errdefer std.fs.cwd().deleteTree(args[2]) catch {};
    var destination = try std.fs.cwd().openDir(args[2], .{});
    defer destination.close();
    var iterator = source.iterate();
    var extracted: usize = 0;
    while (try iterator.next()) |entry| {
        if (entry.kind != .file or !std.mem.endsWith(u8, entry.name, ".apk")) continue;
        try std.io.getStdOut().writer().print("Extracting {s}\n", .{entry.name});
        var file = try source.openFile(entry.name, .{});
        defer file.close();
        extracted += try extract(file, destination);
    }
    if (extracted == 0) return error.NoGameAssets;
    try validate(destination);
    try std.io.getStdOut().writeAll("Preparing graphics settings\n");
    try assets.prepare(destination);
    try std.io.getStdOut().writer().print("Prepared {d} files.\n", .{extracted});
}

fn extract(file: std.fs.File, destination: std.fs.Dir) !usize {
    const stream = file.seekableStream();
    var archive = try std.zip.Iterator(@TypeOf(stream)).init(stream);
    var name_buffer: [4096]u8 = undefined;
    var count: usize = 0;
    while (try archive.next()) |entry| {
        if (entry.filename_len == 0 or entry.filename_len > name_buffer.len) return error.InvalidAssetPath;
        const name = name_buffer[0..entry.filename_len];
        try stream.seekTo(entry.header_zip_offset + @sizeOf(std.zip.CentralDirectoryFileHeader));
        if (try file.reader().readAll(name) != name.len) return error.TruncatedArchive;
        if (!selected(name)) continue;
        if (entry.uncompressed_size > 512 * 1024 * 1024) return error.AssetTooLarge;
        var pack: ?std.fs.Dir = null;
        defer if (pack) |*directory| directory.close();
        // Unity selects this archive by the asset-pack directory name.
        if (std.mem.eql(u8, name, "assets/bin/Data/datapack.unity3d")) {
            try destination.makePath("UnityDataAssetPack");
            pack = try destination.openDir("UnityDataAssetPack", .{});
        }
        if (try entry.extract(stream, .{}, &name_buffer, pack orelse destination) != entry.crc32)
            return error.CrcMismatch;
        count += 1;
    }
    return count;
}

fn selected(name: []const u8) bool {
    if (std.mem.indexOf(u8, name, "..") != null or std.mem.indexOfScalar(u8, name, '\\') != null or
        std.mem.indexOfScalar(u8, name, 0) != null) return false;
    return std.mem.startsWith(u8, name, "assets/") or
        (std.mem.startsWith(u8, name, "lib/arm64-v8a/") and std.mem.endsWith(u8, name, ".so"));
}

fn validate(directory: std.fs.Dir) !void {
    const files = [_][]const u8{
        "assets/bin/Data/boot.config",
        "assets/bin/Data/data.unity3d",
        "assets/bin/Data/Resources/unity default resources",
        "assets/bin/Data/resources.resource",
        "assets/bin/Data/sharedassets0.resource",
        "UnityDataAssetPack/assets/bin/Data/datapack.unity3d",
        "assets/bin/Data/Managed/Metadata/global-metadata.dat",
        "assets/aa/settings.json",
    };
    for (files) |path| {
        var file = directory.openFile(path, .{}) catch return error.MissingAssetPack;
        defer file.close();
        if ((try file.stat()).size == 0) return error.EmptyGameFile;
    }
    for ([_][]const u8{ "libmain.so", "libunity.so", "libil2cpp.so" }) |library| {
        var buffer: [128]u8 = undefined;
        const path = try std.fmt.bufPrint(&buffer, "lib/arm64-v8a/{s}", .{library});
        var file = directory.openFile(path, .{}) catch return error.MissingArm64Libraries;
        defer file.close();
        var header: std.elf.Elf64_Ehdr = undefined;
        if (try file.readAll(std.mem.asBytes(&header)) != @sizeOf(@TypeOf(header))) return error.TruncatedElf;
        try elf.validateHeader(header);
    }
}

test "selects game payload and excludes APK code, other architectures and traversal" {
    for ([_][]const u8{ "assets/bin/Data/boot.config", "assets/aa/Android/level.bundle", "lib/arm64-v8a/libunity.so", "assets/video.mp4" }) |path|
        try std.testing.expect(selected(path));
    for ([_][]const u8{ "classes.dex", "lib/armeabi-v7a/libunity.so", "assets/bin/Data/../../save", "/assets/aa/settings.json", "assets/aa/evil\\file", "assets/aa/evil\x00file" }) |path|
        try std.testing.expect(!selected(path));
}

test "incomplete split set fails validation" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    try std.testing.expectError(error.MissingAssetPack, validate(tmp.dir));
}
