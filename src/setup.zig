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
    if (args.len == 3 and std.mem.eql(u8, args[1], "--check")) {
        return checkPrepared(args[2]);
    }
    if (args.len == 4 and std.mem.eql(u8, args[1], "--install")) {
        return install(allocator, args[2], args[3]);
    }
    if (args.len != 3) {
        try std.io.getStdOut().writeAll("Usage: dave-setup [--install] <input-directory> <new-output-directory>\n       dave-setup --check <prepared-directory>\n");
        return error.InvalidArguments;
    }
    try prepareDirectory(args[1], args[2]);
}

const prepared_marker = "DAVE THE DIVER Android 1.0.35; asset recipe 10\n";
const stage_marker = "DAVE THE DIVER PortMaster setup\n";

fn writeStageMarker(directory: std.fs.Dir) !void {
    const marker = try directory.createFile(".portmaster-setup", .{ .exclusive = true });
    defer marker.close();
    try marker.writeAll(stage_marker);
    try marker.sync();
}

fn markerMatches(directory: std.fs.Dir, name: [:0]const u8, expected: []const u8) !bool {
    const fd = std.posix.openat(directory.fd, name, .{ .ACCMODE = .RDONLY, .NOFOLLOW = true, .CLOEXEC = true }, 0) catch |err| switch (err) {
        error.FileNotFound => return false,
        else => return err,
    };
    const file = std.fs.File{ .handle = fd };
    defer file.close();
    var buffer: [128]u8 = undefined;
    return std.mem.eql(u8, buffer[0..try file.readAll(&buffer)], expected);
}

fn checkPrepared(path: []const u8) !void {
    var directory = try std.fs.cwd().openDir(path, .{ .no_follow = true });
    defer directory.close();
    if (!try markerMatches(directory, ".portmaster-prepared", prepared_marker))
        return error.IncompleteSetup;
    try validate(directory);
}

fn knownPrepared(directory: std.fs.Dir) !bool {
    return try markerMatches(directory, ".portmaster-prepared", prepared_marker) or
        try markerMatches(directory, ".portmaster-prepared", "DAVE THE DIVER Android 1.0.35; asset recipe 9\n") or
        try markerMatches(directory, ".portmaster-prepared", "DAVE THE DIVER Android 1.0.35; asset recipe 8\n") or
        try markerMatches(directory, ".portmaster-prepared", "DAVE THE DIVER Android 1.0.35; asset recipe 7\n") or
        try markerMatches(directory, ".portmaster-prepared", "DAVE THE DIVER Android 1.0.35; asset recipe 6\n") or
        try markerMatches(directory, ".portmaster-prepared", "DAVE THE DIVER Android 1.0.35; asset recipe 5\n") or
        try markerMatches(directory, ".portmaster-prepared", "DAVE THE DIVER Android 1.0.35; asset recipe 4\n") or
        try markerMatches(directory, ".portmaster-prepared", "DAVE THE DIVER Android 1.0.35; asset recipe 3\n") or
        try markerMatches(directory, ".portmaster-prepared", "DAVE THE DIVER Android 1.0.35; asset recipe 2\n") or
        try markerMatches(directory, ".portmaster-prepared", "DAVE THE DIVER Android 1.0.35; asset recipe 1\n");
}

fn recoverStaging(staging: []const u8, output: []const u8) !void {
    var directory = std.fs.cwd().openDir(staging, .{ .iterate = true, .no_follow = true }) catch |err| switch (err) {
        error.FileNotFound => return,
        else => return err,
    };
    defer directory.close();
    var entries = directory.iterate();
    if (!try markerMatches(directory, ".portmaster-setup", stage_marker) and try entries.next() != null)
        return error.UnrecognizedSetupDirectory;
    if (directory.openDir("previous", .{ .no_follow = true })) |existing| {
        var previous = existing;
        defer previous.close();
        if (!try knownPrepared(previous)) return error.UnrecognizedSetupDirectory;
        try validate(previous);
        if (std.fs.cwd().openDir(output, .{ .no_follow = true })) |current| {
            var prepared = current;
            defer prepared.close();
            if (!try markerMatches(prepared, ".portmaster-prepared", prepared_marker))
                return error.UnrecognizedSetupDirectory;
            try validate(prepared);
        } else |err| {
            if (err != error.FileNotFound) return err;
            try std.fs.rename(directory, "previous", std.fs.cwd(), output);
        }
    } else |err| if (err != error.FileNotFound) return err;
    try std.fs.cwd().deleteTree(staging);
}

fn publishPrepared(directory: std.fs.Dir, payload: []const u8, output: []const u8, replacing: bool) !void {
    if (replacing) try std.fs.rename(std.fs.cwd(), output, directory, "previous");
    errdefer if (replacing) std.fs.rename(directory, "previous", std.fs.cwd(), output) catch {};
    try std.fs.cwd().rename(payload, output);
}

fn discardIncomplete(staging: []const u8) void {
    var directory = std.fs.cwd().openDir(staging, .{ .no_follow = true }) catch return;
    defer directory.close();
    directory.access("previous", .{}) catch |err| {
        if (err == error.FileNotFound) std.fs.cwd().deleteTree(staging) catch {};
    };
}

fn install(allocator: std.mem.Allocator, input: []const u8, output: []const u8) !void {
    const staging = try std.fmt.allocPrint(allocator, "{s}.setup", .{output});
    defer allocator.free(staging);
    const lock_path = try std.fmt.allocPrintZ(allocator, "{s}.setup.lock", .{output});
    defer allocator.free(lock_path);
    const fd = try std.posix.openat(std.fs.cwd().fd, lock_path, .{
        .ACCMODE = .RDWR,
        .CREAT = true,
        .NOFOLLOW = true,
        .CLOEXEC = true,
    }, 0o644);
    const lock = std.fs.File{ .handle = fd };
    defer lock.close();
    if (!try lock.tryLock(.exclusive)) return error.SetupAlreadyRunning;
    try recoverStaging(staging, output);
    var replacing = false;
    if (std.fs.cwd().openDir(output, .{ .no_follow = true })) |existing| {
        var directory = existing;
        defer directory.close();
        if (!try knownPrepared(directory)) return error.PathAlreadyExists;
        try validate(directory);
        if (try markerMatches(directory, ".portmaster-prepared", prepared_marker)) return;
        replacing = true;
    } else |err| if (err != error.FileNotFound) return err;

    try std.fs.cwd().makeDir(staging);
    errdefer discardIncomplete(staging);
    var directory = try std.fs.cwd().openDir(staging, .{});
    defer directory.close();
    try writeStageMarker(directory);
    const payload = try std.fs.path.join(allocator, &.{ staging, "gamedata" });
    defer allocator.free(payload);
    try prepareDirectory(input, payload);
    try checkPrepared(payload);
    try publishPrepared(directory, payload, output, replacing);
    try std.fs.cwd().deleteTree(staging);
}

fn prepareDirectory(input: []const u8, output: []const u8) !void {
    var source = try std.fs.cwd().openDir(input, .{ .iterate = true });
    defer source.close();
    // Never merge into an existing installation or leave partial output on failure.
    try std.fs.cwd().makeDir(output);
    errdefer std.fs.cwd().deleteTree(output) catch {};
    var destination = try std.fs.cwd().openDir(output, .{});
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
    if (extracted == 0) extracted = try copyGameFiles(source, destination);
    if (extracted == 0) return error.NoGameAssets;
    try validate(destination);
    try std.io.getStdOut().writeAll("Preparing graphics and audio assets\n");
    try assets.prepare(destination);
    var marker = try destination.createFile(".portmaster-prepared", .{ .exclusive = true });
    defer marker.close();
    try marker.writeAll(prepared_marker);
    try marker.sync();
    try std.io.getStdOut().writer().print("Prepared {d} files.\n", .{extracted});
}

fn copyGameFiles(source: std.fs.Dir, destination: std.fs.Dir) !usize {
    var count: usize = 0;
    var buffer: [64 * 1024]u8 = undefined;
    const pack_path = "UnityDataAssetPack/assets/bin/Data/datapack.unity3d";
    for ([_][]const u8{ "assets", "lib/arm64-v8a", "UnityDataAssetPack/assets/bin/Data" }) |root| {
        var directory = source.openDir(root, .{ .iterate = true, .no_follow = true }) catch |err| switch (err) {
            error.FileNotFound => continue,
            else => return err,
        };
        defer directory.close();
        var walker = try directory.walk(std.heap.page_allocator);
        defer walker.deinit();
        while (try walker.next()) |entry| {
            if (entry.kind == .sym_link) return error.InvalidAssetPath;
            if (entry.kind != .file) continue;
            var path_buffer: [4096]u8 = undefined;
            const path = try std.fmt.bufPrint(&path_buffer, "{s}/{s}", .{ root, entry.path });
            if (!selected(path) and !std.mem.eql(u8, path, pack_path)) continue;
            const target = if (std.mem.eql(u8, path, "assets/bin/Data/datapack.unity3d")) pack_path else path;
            var input = try directory.openFile(entry.path, .{});
            defer input.close();
            if (try fileSize(input) > 512 * 1024 * 1024) return error.AssetTooLarge;
            try makeDirectories(destination, std.fs.path.dirname(target).?);
            var output = try destination.createFile(target, .{ .exclusive = true });
            defer output.close();
            while (true) {
                const size = try input.read(&buffer);
                if (size == 0) break;
                try output.writeAll(buffer[0..size]);
            }
            count += 1;
        }
    }
    return count;
}

// Zig 0.14 File.stat/getEndPos require statx, absent from muOS's Linux 4.9.
fn fileSize(file: std.fs.File) std.posix.FStatError!u64 {
    return @intCast((try std.posix.fstat(file.handle)).size);
}

// Dir.makePath also uses statx when a parent already exists.
fn makeDirectories(directory: std.fs.Dir, path: []const u8) !void {
    var components = try std.fs.path.componentIterator(path);
    while (components.next()) |component| {
        directory.makeDir(component.path) catch |err| switch (err) {
            error.PathAlreadyExists => {
                var existing = try directory.openDir(component.path, .{ .no_follow = true });
                existing.close();
            },
            else => return err,
        };
    }
}

fn extract(file: std.fs.File, destination: std.fs.Dir) !usize {
    const stream = std.io.SeekableStream(
        std.fs.File,
        std.fs.File.SeekError,
        std.fs.File.GetSeekPosError,
        std.fs.File.seekTo,
        std.fs.File.seekBy,
        std.fs.File.getPos,
        fileSize,
    ){ .context = file };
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
            try makeDirectories(destination, "UnityDataAssetPack");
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
        if (try fileSize(file) == 0) return error.EmptyGameFile;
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

test "staging marker is closed before directory cleanup" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    try tmp.dir.makeDir("stage");
    {
        var stage = try tmp.dir.openDir("stage", .{});
        defer stage.close();
        try writeStageMarker(stage);
        try std.testing.expect(try markerMatches(stage, ".portmaster-setup", stage_marker));
    }
    try tmp.dir.deleteTree("stage");
    try std.testing.expectError(error.FileNotFound, tmp.dir.openDir("stage", .{}));
}
