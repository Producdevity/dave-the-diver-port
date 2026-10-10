const std = @import("std");
const serialized = @import("serialized_file.zig");
const rebuild = @import("bundle_rebuild.zig");
const strings = @import("catalogue_strings.zig");
const recipe = @import("effects_recipe.zig");

pub fn prepare(directory: std.fs.Dir) !void {
    const path = "assets/aa/Android/" ++ recipe.name;
    const input = try directory.openFile(path, .{});
    defer input.close();
    const catalogue = try directory.openFile("assets/aa/catalog.bin", .{});
    defer catalogue.close();
    const output = try directory.createFile(path ++ ".patch", .{ .exclusive = true });
    defer output.close();
    errdefer directory.deleteFile(path ++ ".patch") catch {};
    const bindings = try directory.createFile("effects-bindings.bin.patch", .{ .exclusive = true });
    defer bindings.close();
    errdefer directory.deleteFile("effects-bindings.bin.patch") catch {};
    try writeBindings(std.heap.page_allocator, input, catalogue, bindings);
    try convert(std.heap.page_allocator, input, output);
    try output.sync();
    try directory.rename(path ++ ".patch", path);
    try directory.rename("effects-bindings.bin.patch", "effects-bindings.bin");
}

pub fn convert(allocator: std.mem.Allocator, input: std.fs.File, output: std.fs.File) !void {
    try @import("object_recipe.zig").convert(allocator, input, output, recipe);
}

pub fn writeBindings(allocator: std.mem.Allocator, input: std.fs.File, catalogue: std.fs.File, output: std.fs.File) !void {
    if (!std.mem.eql(u8, &try @import("bundle.zig").hash(catalogue), &@import("scene.zig").catalogue_hash))
        return error.UnsupportedGameVersion;
    var source = try rebuild.Source.open(allocator, input, recipe.hash);
    defer source.deinit();
    if (source.nodes.len != 1) return error.InvalidEffects;
    var file = try serialized.File.open(allocator, &source, source.nodes[0]);
    defer file.deinit();
    const object = try file.find(-6690377131929256741);
    if (object.class != 114 or object.size != 1132 or file.objects.len != 2) return error.InvalidEffects;
    var bytes: [1132]u8 = undefined;
    try file.read(object, 0, &bytes);
    if (std.mem.readInt(u32, bytes[48..52], .little) != 54) return error.InvalidEffects;
    if ((try std.posix.fstat(output.handle)).size != 0 or output.handle == input.handle or output.handle == catalogue.handle)
        return error.InvalidEffects;
    var buffer = std.io.bufferedWriter(output.writer());
    const writer = buffer.writer();
    try writer.writeAll("DDEFX001");
    try writer.writeInt(u32, recipe.bindings.len, .little);
    for (recipe.bindings, 0..) |binding, index| {
        if (binding.index >= 54 or (index != 0 and binding.index <= recipe.bindings[index - 1].index)) return error.InvalidEffects;
        const at = 52 + @as(usize, binding.index) * 20;
        const count = std.mem.readInt(i32, bytes[at + 12 ..][0..4], .little);
        if (count < 1 or count > 512 or std.mem.readInt(u32, bytes[at + 16 ..][0..4], .little) != 0) return error.InvalidEffects;
        var key_buffer: [2048]u8 = undefined;
        const key = try strings.read(catalogue, binding.key, &key_buffer);
        if (!std.mem.startsWith(u8, key, "Assets/") or !std.mem.endsWith(u8, key, ".prefab")) return error.InvalidEffects;
        const name = std.fs.path.stem(key);
        if (name.len == 0 or name.len > 128) return error.InvalidEffects;
        try writer.writeInt(u16, @intCast(name.len), .little);
        try writer.writeInt(u16, @intCast(key.len), .little);
        try writer.writeInt(u32, @intCast(count), .little);
        try writer.writeAll(name);
        try writer.writeAll(key);
    }
    try buffer.flush();
    try output.sync();
}
