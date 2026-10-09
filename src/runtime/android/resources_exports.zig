const std = @import("std");
const resources = @import("resources");
comptime {
    _ = @import("jni_string");
}
const allocator = std.heap.page_allocator;
pub export fn dave_resources_open(path: [*:0]const u8) ?*resources.Table {
    return open(std.mem.span(path)) catch |err| {
        std.debug.print("APK resource index failed: {s}: {s}\n", .{ path, @errorName(err) });
        return null;
    };
}
fn open(path: []const u8) !*resources.Table {
    const file = try std.fs.cwd().openFile(path, .{});
    defer file.close();
    const table = try allocator.create(resources.Table);
    errdefer allocator.destroy(table);
    table.* = try resources.readApk(allocator, file);
    return table;
}
pub export fn dave_resources_close(table: *resources.Table) void {
    table.deinit();
    allocator.destroy(table);
}
pub export fn dave_resources_identifier(table: *const resources.Table, name: [*:0]const u8, kind: [*:0]const u8, package: [*:0]const u8) u32 {
    return table.identifier(std.mem.span(name), std.mem.span(kind), std.mem.span(package));
}
