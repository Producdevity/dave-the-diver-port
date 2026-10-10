const std = @import("std");
const serialized = @import("serialized_file.zig");
pub const File = serialized.File;
pub const Source = serialized.Source;
const Object = serialized.Object;

pub fn ownership(allocator: std.mem.Allocator, file: *File, roots: []const Object) ![]u8 {
    try file.cacheData(16 * 1024 * 1024);
    if (roots.len == 0 or roots.len > 254) return error.InvalidHierarchy;
    const owners = try allocator.alloc(u8, file.objects.len);
    errdefer allocator.free(owners);
    @memset(owners, 255);
    var pending = std.ArrayList(Object).init(allocator);
    defer pending.deinit();
    for (roots, 0..) |root, owner| {
        try pending.append(root);
        while (pending.pop()) |transform| {
            var pointer: [12]u8 = undefined;
            try file.read(transform, 0, &pointer);
            const go = try local(file, &pointer);
            if (go.class != 1) return error.InvalidHierarchy;
            var count_bytes: [4]u8 = undefined;
            try file.read(go, 0, &count_bytes);
            const count = std.mem.readInt(u32, &count_bytes, .little);
            if (count == 0 or count > 128 or 4 + count * 12 > go.size) return error.InvalidHierarchy;
            if (owners[go.index] != 255) return error.InvalidHierarchy;
            owners[go.index] = @intCast(owner);
            var contains_transform = false;
            for (0..count) |index| {
                try file.read(go, @intCast(4 + index * 12), &pointer);
                const component = try local(file, &pointer);
                if (owners[component.index] != 255) return error.InvalidHierarchy;
                owners[component.index] = @intCast(owner);
                contains_transform = contains_transform or component.id == transform.id;
            }
            if (!contains_transform) return error.InvalidHierarchy;
            const descendants = try children(allocator, file, transform);
            defer allocator.free(descendants);
            try pending.appendSlice(descendants);
            if (pending.items.len > file.objects.len) return error.InvalidHierarchy;
        }
    }
    return owners;
}

fn local(file: *File, pointer: *const [12]u8) !Object {
    if (std.mem.readInt(u32, pointer[0..4], .little) != 0) return error.InvalidHierarchy;
    return file.find(std.mem.readInt(i64, pointer[4..12], .little));
}

pub fn children(allocator: std.mem.Allocator, file: *File, transform: Object) ![]Object {
    if (transform.class != 4 and transform.class != 224) return error.InvalidHierarchy;
    var count_bytes: [4]u8 = undefined;
    try file.read(transform, 52, &count_bytes);
    const count = std.mem.readInt(u32, &count_bytes, .little);
    if (count > 10000 or 56 + count * 12 > transform.size) return error.InvalidHierarchy;
    const result = try allocator.alloc(Object, count);
    errdefer allocator.free(result);
    for (result, 0..) |*child, index| {
        var pointer: [12]u8 = undefined;
        try file.read(transform, @intCast(56 + index * 12), &pointer);
        child.* = try local(file, &pointer);
    }
    return result;
}
