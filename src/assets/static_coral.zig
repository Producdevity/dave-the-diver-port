const std = @import("std");
const recipe = @import("static_coral_recipe.zig");

pub fn prepare(directory: std.fs.Dir) !void {
    const path = "assets/aa/Android/" ++ recipe.name;
    const input = try directory.openFile(path, .{});
    defer input.close();
    const output = try directory.createFile(path ++ ".patch", .{ .exclusive = true });
    defer output.close();
    errdefer directory.deleteFile(path ++ ".patch") catch {};
    try convert(std.heap.page_allocator, input, output);
    try output.sync();
    try directory.rename(path ++ ".patch", path);
}

pub fn convert(allocator: std.mem.Allocator, input: std.fs.File, output: std.fs.File) !void {
    try @import("object_recipe.zig").convert(allocator, input, output, recipe);
}
