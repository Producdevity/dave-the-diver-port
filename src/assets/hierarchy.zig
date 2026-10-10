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

pub fn path(allocator: std.mem.Allocator, file: *File, object: Object, root: i64) ![]u8 {
    var names: [2048]u8 = undefined;
    var ranges: [128]struct { at: usize, length: usize } = undefined;
    var visited: [128]i64 = undefined;
    var used: usize = 0;
    var count: usize = 0;
    var go = object;
    while (true) {
        if (go.class != 1 or count == ranges.len or std.mem.indexOfScalar(i64, visited[0..count], go.id) != null)
            return error.InvalidHierarchy;
        visited[count] = go.id;
        var bytes: [4]u8 = undefined;
        try file.read(go, 0, &bytes);
        const components = std.mem.readInt(u32, &bytes, .little);
        if (components == 0 or components > 128) return error.InvalidHierarchy;
        const name_at = 8 + components * 12;
        try file.read(go, name_at, &bytes);
        const size = std.mem.readInt(u32, &bytes, .little);
        if (size == 0 or size > names.len - used) return error.InvalidHierarchy;
        try file.read(go, name_at + 4, names[used..][0..size]);
        for (names[used..][0..size]) |character| if (character < 32 or character > 126 or character == '/') return error.InvalidHierarchy;
        ranges[count] = .{ .at = used, .length = size };
        used += size;
        count += 1;
        if (go.id == root) break;
        var pointer: [12]u8 = undefined;
        try file.read(go, 4, &pointer);
        const transform = try local(file, &pointer);
        if (transform.class != 4 and transform.class != 224) return error.InvalidHierarchy;
        try file.read(transform, 52, &bytes);
        const descendants = std.mem.readInt(u32, &bytes, .little);
        if (descendants > 10000) return error.InvalidHierarchy;
        try file.read(transform, 56 + descendants * 12, &pointer);
        const parent = try local(file, &pointer);
        if (parent.class != 4 and parent.class != 224) return error.InvalidHierarchy;
        try file.read(parent, 0, &pointer);
        go = try local(file, &pointer);
    }
    if (used + count - 1 > names.len) return error.InvalidHierarchy;
    const result = try allocator.alloc(u8, used + count - 1);
    var at: usize = 0;
    while (count != 0) {
        count -= 1;
        const range = ranges[count];
        @memcpy(result[at..][0..range.length], names[range.at..][0..range.length]);
        at += range.length;
        if (count != 0) {
            result[at] = '/';
            at += 1;
        }
    }
    return result;
}
