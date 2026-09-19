const std = @import("std");
const loader = @import("loader");

fn add(a: c_int, b: c_int) callconv(.c) c_int {
    return a + b;
}

fn lookup(_: ?*anyopaque, name: [:0]const u8) ?usize {
    return if (std.mem.eql(u8, name, "host_add")) @intFromPtr(&add) else null;
}

pub fn main() !void {
    const allocator = std.heap.page_allocator;
    const args = try std.process.argsAlloc(allocator);
    defer std.process.argsFree(allocator, args);
    if (args.len != 2) return error.ExpectedFixturePath;
    var image = try loader.Image.open(args[1]);
    defer image.close();
    try image.link(.{ .lookup = lookup });
    const state: *c_int = @ptrFromInt(try image.findSymbol("fixture_state") orelse return error.MissingSymbol);
    if (state.* != 0) return error.BssNotZero;
    try image.initialize();
    const run: *const fn () callconv(.c) c_int = @ptrFromInt(try image.findSymbol("fixture_run") orelse return error.MissingSymbol);
    if (run() != 12) return error.RelocationOrConstructorFailure;
    image.initialize() catch |err| {
        if (err != error.ElfAlreadyInitialized) return err;
        std.debug.print("Passed: mapping, BSS, relocations, imports and constructor lifecycle\n", .{});
        return;
    };
    return error.ConstructorRanTwice;
}
