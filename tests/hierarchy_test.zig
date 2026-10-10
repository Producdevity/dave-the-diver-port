const std = @import("std");
const hierarchy = @import("hierarchy");
const Object = @typeInfo(@TypeOf(@as(hierarchy.File, undefined).objects)).pointer.child;
const allocator = std.testing.allocator;

fn pointer(bytes: []u8, id: i64) void {
    @memset(bytes[0..12], 0);
    std.mem.writeInt(i64, bytes[4..12], id, .little);
}

fn fixture(objects: *[6]Object, data: *[768]u8) hierarchy.File {
    @memset(data, 0);
    for (objects, 0..) |*object, index| {
        object.* = .{ .index = @intCast(index), .id = @intCast(index + 1), .offset = index * 128, .size = 128, .class = if (index % 2 == 0) 224 else 1 };
        const bytes = data[index * 128 ..][0..128];
        if (index % 2 == 0) {
            pointer(bytes, @intCast(index + 2));
        } else {
            std.mem.writeInt(u32, bytes[0..4], 1, .little);
            pointer(bytes[4..], @intCast(index));
        }
    }
    std.mem.writeInt(u32, data[52..56], 1, .little);
    pointer(data[56..], 3);
    return .{ .allocator = allocator, .source = undefined, .node = undefined, .data_offset = 0, .metadata_size = 0, .objects = objects, .cached_data = data };
}

test "selected subtrees retain their components and leave other roots unowned" {
    var objects: [6]Object = undefined;
    var data: [768]u8 = undefined;
    var file = fixture(&objects, &data);
    const owners = try hierarchy.ownership(allocator, &file, &.{objects[0]});
    defer allocator.free(owners);
    try std.testing.expectEqualSlices(u8, &.{ 0, 0, 0, 0, 255, 255 }, owners);
    const both = try hierarchy.ownership(allocator, &file, &.{ objects[0], objects[4] });
    defer allocator.free(both);
    try std.testing.expectEqualSlices(u8, &.{ 0, 0, 0, 0, 1, 1 }, both);
    try std.testing.expectEqual(@as(i64, 4), (try file.find(4)).id);
    try std.testing.expectError(error.MissingObject, file.find(7));
    var bytes: [12]u8 = undefined;
    try std.testing.expectError(error.InvalidRange, file.read(objects[0], 127, &bytes));
}

test "hierarchy rejects cycles, shared children and invalid component pointers" {
    var objects: [6]Object = undefined;
    var data: [768]u8 = undefined;
    var file = fixture(&objects, &data);
    try std.testing.expectError(error.InvalidHierarchy, hierarchy.ownership(allocator, &file, &.{}));
    try std.testing.expectError(error.InvalidHierarchy, hierarchy.ownership(allocator, &file, &.{ objects[0], objects[2] }));
    pointer(data[56..], 1);
    try std.testing.expectError(error.InvalidHierarchy, hierarchy.ownership(allocator, &file, &.{objects[0]}));
    file = fixture(&objects, &data);
    std.mem.writeInt(u32, data[56..60], 1, .little);
    try std.testing.expectError(error.InvalidHierarchy, hierarchy.ownership(allocator, &file, &.{objects[0]}));
    file = fixture(&objects, &data);
    pointer(data[132..], 7);
    try std.testing.expectError(error.MissingObject, hierarchy.ownership(allocator, &file, &.{objects[0]}));
    file = fixture(&objects, &data);
    std.mem.writeInt(u32, data[128..132], 1000, .little);
    try std.testing.expectError(error.InvalidHierarchy, hierarchy.ownership(allocator, &file, &.{objects[0]}));
    file = fixture(&objects, &data);
    objects[0].size = 55;
    try std.testing.expectError(error.InvalidRange, hierarchy.ownership(allocator, &file, &.{objects[0]}));
}

test "hierarchy paths preserve original names and reject cyclic or external parents" {
    var objects: [6]Object = undefined;
    var data: [768]u8 = undefined;
    var file = fixture(&objects, &data);
    std.mem.writeInt(u32, data[148..152], 4, .little);
    @memcpy(data[152..156], "Root");
    std.mem.writeInt(u32, data[404..408], 5, .little);
    @memcpy(data[408..413], "Child");
    pointer(data[312..], 1);
    const path = try hierarchy.path(allocator, &file, objects[3], 2);
    defer allocator.free(path);
    try std.testing.expectEqualStrings("Root/Child", path);
    pointer(data[312..], 3);
    try std.testing.expectError(error.InvalidHierarchy, hierarchy.path(allocator, &file, objects[3], 2));
    pointer(data[312..], 1);
    std.mem.writeInt(u32, data[312..316], 1, .little);
    try std.testing.expectError(error.InvalidHierarchy, hierarchy.path(allocator, &file, objects[3], 2));
    std.mem.writeInt(u32, data[312..316], 0, .little);
    data[153] = '/';
    try std.testing.expectError(error.InvalidHierarchy, hierarchy.path(allocator, &file, objects[3], 2));
    data[153] = 'o';
    std.mem.writeInt(u32, data[148..152], 3000, .little);
    try std.testing.expectError(error.InvalidHierarchy, hierarchy.path(allocator, &file, objects[3], 2));
}
