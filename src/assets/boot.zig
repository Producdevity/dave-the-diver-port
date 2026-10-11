const std = @import("std");

const path = "assets/bin/Data/boot.config";

pub fn prepare(directory: std.fs.Dir) !void {
    const source = try directory.openFile(path, .{});
    defer source.close();
    var buffer: [4096]u8 = undefined;
    const bytes = buffer[0..try source.readAll(&buffer)];
    var hash: [32]u8 = undefined;
    std.crypto.hash.sha2.Sha256.hash(bytes, &hash, .{});
    const hex = std.fmt.bytesToHex(hash, .lower);
    if (!std.mem.eql(u8, &hex, "5d5ccfb76065f4c1779797caa6f055199c0de579f4e9259179c3756b8a44b857"))
        return error.UnsupportedGameVersion;

    const settings = "gfx-disable-mt-rendering=0\ngfx-threading-mode=2\n";
    @memcpy(bytes[0..settings.len], settings);
    const output = try directory.createFile(path ++ ".patch", .{ .exclusive = true });
    defer output.close();
    errdefer directory.deleteFile(path ++ ".patch") catch {};
    try output.writeAll(bytes);
    try output.writeAll(
        "memorysetup-main-allocator-block-size=4194304\n" ++
            "memorysetup-thread-allocator-block-size=4194304\n" ++
            "memorysetup-gfx-main-allocator-block-size=4194304\n" ++
            "memorysetup-gfx-thread-allocator-block-size=4194304\n" ++
            "memorysetup-job-temp-allocator-block-size=1048576\n" ++
            "gfx-ring-buffer-size=1048576\n",
    );
    try directory.rename(path ++ ".patch", path);
}
