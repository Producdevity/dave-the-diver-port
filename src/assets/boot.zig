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
    if (!std.mem.eql(u8, &hex, "61917f35d320ce546a331a37bd37e0880cab14cd31d84684403fa1c56eb569eb"))
        return error.UnsupportedGameVersion;

    const settings = "gfx-disable-mt-rendering=0\ngfx-threading-mode=2\n";
    @memcpy(bytes[0..settings.len], settings);
    const output = try directory.createFile(path ++ ".patch", .{ .exclusive = true });
    defer output.close();
    errdefer directory.deleteFile(path ++ ".patch") catch {};
    try output.writeAll(bytes);
    try directory.rename(path ++ ".patch", path);
}
