const std = @import("std");
const rebuild = @import("bundle_rebuild.zig");
const serialized = @import("serialized_file.zig");

extern fn dave_portrait_begin() ?*anyopaque;
extern fn dave_portrait_encode(*anyopaque, [*]const u8, usize, c_uint, c_uint, [*]u8, usize) c_int;
extern fn dave_portrait_finish(*anyopaque) void;

pub const name = "2934249a9801988ec1391f39031b5602.bundle";
const resource_name = "CAB-176a05ae29c631d2b720489dc74ac908.resS";
const original_size = 11184812;
const encoded_size = 2796240;
const resource_offset = 671536;
const original_hash = value: {
    var hash: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&hash, "7ebb8d5b442414894c8314720d7170f94289c65a436f52532ffc92db4fb9e67a") catch unreachable;
    break :value hash;
};

pub fn convert(allocator: std.mem.Allocator, input: std.fs.File, output: std.fs.File) !void {
    var source = try rebuild.Source.open(allocator, input, original_hash);
    defer source.deinit();
    if (source.nodes.len != 3 or !std.mem.eql(u8, source.nodes[1].name, resource_name) or
        resource_offset > source.nodes[1].length or original_size > source.nodes[1].length - resource_offset)
        return error.InvalidPortrait;
    var file = try serialized.File.open(allocator, &source, source.nodes[0]);
    defer file.deinit();
    const object = try file.find(7648199329433294018);
    if (object.class != 28 or object.size != 216) return error.InvalidPortrait;
    var header: [216]u8 = undefined;
    try file.read(object, 0, &header);
    if (std.mem.readInt(u32, header[32..36], .little) != original_size or
        std.mem.readInt(u32, header[40..44], .little) != 4 or
        std.mem.readInt(u32, header[44..48], .little) != 12 or
        std.mem.readInt(u64, header[112..120], .little) != resource_offset or
        std.mem.readInt(u32, header[120..124], .little) != original_size)
        return error.InvalidPortrait;
    std.mem.writeInt(u32, header[32..36], encoded_size, .little);
    std.mem.writeInt(u32, header[40..44], 48, .little);
    std.mem.writeInt(u32, header[120..124], encoded_size, .little);
    const encoded = try allocator.alloc(u8, encoded_size);
    defer allocator.free(encoded);
    const context = dave_portrait_begin() orelse return error.PortraitCompressionFailed;
    defer dave_portrait_finish(context);
    var width: u32 = 1024;
    var height: u32 = 2048;
    var cursor: usize = 0;
    var offset: u64 = source.nodes[1].offset + resource_offset;
    for (0..12) |mip| {
        const pixels = try allocator.alloc(u8, @as(usize, width) * height * 4);
        defer allocator.free(pixels);
        try source.readAt(offset, pixels);
        const size = @as(usize, (width + 3) / 4) * ((height + 3) / 4) * 16;
        if (size > encoded.len - cursor or
            dave_portrait_encode(context, pixels.ptr, pixels.len, width, height, encoded[cursor..].ptr, size) != 0)
            return error.PortraitCompressionFailed;
        offset += pixels.len;
        cursor += size;
        width = @max(1, width / 2);
        height = @max(1, height / 2);
        std.debug.print("Portrait mip {d}/12\n", .{mip + 1});
    }
    if (cursor != encoded.len or offset != source.nodes[1].offset + resource_offset + original_size)
        return error.InvalidPortrait;
    const object_offset = file.data_offset + object.offset;
    const scene = source.nodes[0];
    const scene_parts = [_]rebuild.Part{
        .{ .copy = .{ .offset = scene.offset, .length = object_offset } },
        .{ .literal = &header },
        .{ .copy = .{ .offset = scene.offset + object_offset + object.size, .length = scene.length - object_offset - object.size } },
    };
    const resource = source.nodes[1];
    const resource_parts = [_]rebuild.Part{
        .{ .copy = .{ .offset = resource.offset, .length = resource_offset } },
        .{ .literal = encoded },
        .{ .zeros = original_size - encoded_size },
        .{ .copy = .{ .offset = resource.offset + resource_offset + original_size, .length = resource.length - resource_offset - original_size } },
    };
    const remaining = source.nodes[2];
    const remaining_parts = [_]rebuild.Part{.{ .copy = .{ .offset = remaining.offset, .length = remaining.length } }};
    try rebuild.rebuild(allocator, &source, output, &.{
        .{ .name = scene.name, .flags = scene.flags, .parts = &scene_parts },
        .{ .name = resource.name, .flags = resource.flags, .parts = &resource_parts },
        .{ .name = remaining.name, .flags = remaining.flags, .parts = &remaining_parts },
    });
}

pub fn prepare(directory: std.fs.Dir) !void {
    const path = "assets/aa/Android/" ++ name;
    const temporary = path ++ ".patch";
    const input = try directory.openFile(path, .{});
    defer input.close();
    const output = try directory.createFile(temporary, .{ .exclusive = true });
    defer output.close();
    errdefer directory.deleteFile(temporary) catch {};
    try convert(std.heap.page_allocator, input, output);
    try directory.rename(temporary, path);
}
