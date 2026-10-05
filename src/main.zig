const std = @import("std");
const player = @import("runtime/player.zig");

pub fn main() void {
    run() catch |err| {
        std.debug.print("Game startup failed: {s}\n", .{@errorName(err)});
        std.process.exit(1);
    };
}

fn run() !void {
    const allocator = std.heap.page_allocator;
    const args = try std.process.argsAlloc(allocator);
    defer std.process.argsFree(allocator, args);
    if (args.len != 2) {
        std.debug.print("Usage: dave.aarch64 <game-data-directory>\n", .{});
        return error.InvalidArguments;
    }
    const path = try std.fs.cwd().realpathAlloc(allocator, args[1]);
    defer allocator.free(path);
    try player.run(path);
}
