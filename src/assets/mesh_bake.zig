const std = @import("std");
const pose = @import("mesh_pose.zig");
pub const serialized = @import("serialized_file.zig");
pub const World = pose.World;

pub const Copy = struct { offset: u32, length: u32 };
pub const Layout = struct {
    id: i64,
    source_size: u32,
    output_size: u32,
    parts: []const Copy,
    vertex_offset: u32,
    source_vertex_offset: u32,
    vertex_count: u32,
    weights_offset: u32,
    bindpose_offset: u32,
    bones: u32,
    bounds_offsets: []const u32,
};
pub const Instance = struct { transform: i64, bones: []const i64 };

fn vector(bytes: []const u8, offset: usize) !pose.Vector {
    return .{ try pose.float(bytes, offset), try pose.float(bytes, offset + 4), try pose.float(bytes, offset + 8) };
}

fn writeFloat(bytes: []u8, offset: usize, value: f64) !void {
    if (offset > bytes.len or bytes.len - offset < 4 or !std.math.isFinite(value)) return error.InvalidMeshBake;
    const narrowed: f32 = @floatCast(value);
    if (!std.math.isFinite(narrowed)) return error.InvalidMeshBake;
    std.mem.writeInt(u32, bytes[offset..][0..4], @bitCast(narrowed), .little);
}

pub fn bake(allocator: std.mem.Allocator, file: *serialized.File, world: *pose.World, layout: Layout, instance: Instance) ![]u8 {
    if (layout.source_size > 4 * 1024 * 1024 or layout.output_size > 4 * 1024 * 1024 or
        layout.output_size == 0 or layout.bones == 0 or layout.bones > 128 or
        instance.bones.len != layout.bones or layout.vertex_count == 0 or layout.vertex_count > 65536 or
        layout.parts.len == 0 or layout.parts.len > 64 or layout.bounds_offsets.len == 0 or layout.bounds_offsets.len > 256)
        return error.InvalidMeshBake;
    const object = try file.find(layout.id);
    if (object.class != 43 or object.size != layout.source_size) return error.InvalidMeshBake;
    const original = try allocator.alloc(u8, object.size);
    defer allocator.free(original);
    try file.read(object, 0, original);
    const output = try allocator.alloc(u8, layout.output_size);
    errdefer allocator.free(output);
    var cursor: usize = 0;
    for (layout.parts) |part| {
        if (part.offset > original.len or part.length > original.len - part.offset or part.length > output.len - cursor)
            return error.InvalidMeshBake;
        @memcpy(output[cursor..][0..part.length], original[part.offset..][0..part.length]);
        cursor += part.length;
    }
    if (cursor != output.len or layout.vertex_offset > output.len or layout.vertex_count > (output.len - layout.vertex_offset) / 40 or
        layout.source_vertex_offset > original.len or layout.weights_offset > original.len - layout.source_vertex_offset or
        layout.vertex_count > (original.len - layout.source_vertex_offset - layout.weights_offset) / 32 or
        layout.bindpose_offset > original.len or layout.bones > (original.len - layout.bindpose_offset) / 64)
        return error.InvalidMeshBake;
    var matrices: [128]pose.Matrix = undefined;
    const inverse = try pose.inverse(try world.get(instance.transform));
    for (instance.bones, matrices[0..layout.bones], 0..) |bone, *matrix, i| {
        var bind: pose.Matrix = undefined;
        for (0..4) |row| for (0..4) |column| {
            bind[row][column] = try pose.float(original, layout.bindpose_offset + i * 64 + (row * 4 + column) * 4);
        };
        matrix.* = pose.multiply(pose.multiply(inverse, try world.get(bone)), bind);
    }
    var low: pose.Vector = @splat(std.math.inf(f64));
    var high: pose.Vector = @splat(-std.math.inf(f64));
    for (0..layout.vertex_count) |i| {
        const weights_at = layout.source_vertex_offset + layout.weights_offset + i * 32;
        var weights: [4]f64 = undefined;
        var indices: [4]u32 = undefined;
        for (0..4) |j| {
            weights[j] = try pose.float(original, weights_at + j * 4);
            indices[j] = std.mem.readInt(u32, original[weights_at + 16 + j * 4 ..][0..4], .little);
        }
        const matrix = try pose.blend(matrices[0..layout.bones], weights, indices);
        const at = layout.vertex_offset + i * 40;
        const position = pose.point(matrix, try vector(output, at));
        const normal = try pose.direction(matrix, try vector(output, at + 12));
        const tangent = try pose.direction(matrix, try vector(output, at + 24));
        for (0..3) |j| {
            try writeFloat(output, at + j * 4, position[j]);
            try writeFloat(output, at + 12 + j * 4, normal[j]);
            try writeFloat(output, at + 24 + j * 4, tangent[j]);
            low[j] = @min(low[j], position[j]);
            high[j] = @max(high[j], position[j]);
        }
    }
    for (layout.bounds_offsets) |at| {
        if (at > output.len or output.len - at < 24 or
            (at < layout.vertex_offset + layout.vertex_count * 40 and at + 24 > layout.vertex_offset))
            return error.InvalidMeshBake;
        for (0..3) |j| {
            try writeFloat(output, at + j * 4, (low[j] + high[j]) / 2);
            try writeFloat(output, at + 12 + j * 4, (high[j] - low[j]) / 2);
        }
    }
    return output;
}
