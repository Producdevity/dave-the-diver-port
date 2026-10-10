const std = @import("std");
const serialized = @import("serialized_file.zig");

pub const Matrix = [4][4]f64;
pub const Vector = [3]f64;
pub const identity: Matrix = .{ .{ 1, 0, 0, 0 }, .{ 0, 1, 0, 0 }, .{ 0, 0, 1, 0 }, .{ 0, 0, 0, 1 } };

pub fn multiply(a: Matrix, b: Matrix) Matrix {
    var result: Matrix = @splat(@splat(0));
    for (0..4) |row| for (0..4) |column| {
        for (0..4) |i| result[row][column] += a[row][i] * b[i][column];
    };
    return result;
}

pub fn inverse(a: Matrix) !Matrix {
    if (!std.mem.eql(f64, &a[3], &identity[3])) return error.InvalidMeshPose;
    var result = identity;
    for (0..3) |row| for (0..3) |column| {
        const x = (column + 1) % 3;
        const y = (column + 2) % 3;
        const u = (row + 1) % 3;
        const v = (row + 2) % 3;
        result[row][column] = a[x][u] * a[y][v] - a[x][v] * a[y][u];
    };
    const determinant = a[0][0] * result[0][0] + a[0][1] * result[1][0] + a[0][2] * result[2][0];
    if (!std.math.isFinite(determinant) or @abs(determinant) < 1e-12) return error.InvalidMeshPose;
    for (0..3) |row| {
        for (0..3) |column| result[row][column] /= determinant;
        result[row][3] = -(result[row][0] * a[0][3] + result[row][1] * a[1][3] + result[row][2] * a[2][3]);
    }
    return result;
}

pub fn point(matrix: Matrix, value: Vector) Vector {
    var result: Vector = undefined;
    for (&result, 0..) |*component, row|
        component.* = matrix[row][0] * value[0] + matrix[row][1] * value[1] + matrix[row][2] * value[2] + matrix[row][3];
    return result;
}

pub fn direction(matrix: Matrix, value: Vector) !Vector {
    var result: Vector = undefined;
    var square: f64 = 0;
    for (&result, 0..) |*component, row| {
        component.* = matrix[row][0] * value[0] + matrix[row][1] * value[1] + matrix[row][2] * value[2];
        square += component.* * component.*;
    }
    if (!std.math.isFinite(square) or square < 1e-16) return error.InvalidMeshPose;
    const length = @sqrt(square);
    for (&result) |*component| component.* /= length;
    return result;
}

pub fn blend(matrices: []const Matrix, weights: [4]f64, indices: [4]u32) !Matrix {
    var sum: f64 = 0;
    var result: Matrix = @splat(@splat(0));
    for (weights, indices) |weight, index| {
        if (!std.math.isFinite(weight) or weight < 0 or index >= matrices.len) return error.InvalidMeshPose;
        sum += weight;
        for (0..4) |row| for (0..4) |column| {
            result[row][column] += weight * matrices[index][row][column];
        };
    }
    if (@abs(sum - 1) > 1e-5) return error.InvalidMeshPose;
    return result;
}

pub fn float(bytes: []const u8, offset: usize) !f64 {
    if (offset > bytes.len or bytes.len - offset < 4) return error.InvalidMeshPose;
    const value: f32 = @bitCast(std.mem.readInt(u32, bytes[offset..][0..4], .little));
    if (!std.math.isFinite(value)) return error.InvalidMeshPose;
    return value;
}

fn local(bytes: []const u8) !Matrix {
    const x = try float(bytes, 12);
    const y = try float(bytes, 16);
    const z = try float(bytes, 20);
    const w = try float(bytes, 24);
    var result: Matrix = .{
        .{ 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), try float(bytes, 28) },
        .{ 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), try float(bytes, 32) },
        .{ 2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y), try float(bytes, 36) },
        identity[3],
    };
    for (0..3) |column| {
        const scale = try float(bytes, 40 + column * 4);
        for (0..3) |row| result[row][column] *= scale;
    }
    return result;
}

pub const World = struct {
    file: *serialized.File,
    cache: std.AutoHashMap(i64, Matrix),

    pub fn init(allocator: std.mem.Allocator, file: *serialized.File) World {
        return .{ .file = file, .cache = std.AutoHashMap(i64, Matrix).init(allocator) };
    }

    pub fn deinit(self: *World) void {
        self.cache.deinit();
    }

    pub fn get(self: *World, id: i64) !Matrix {
        var pending: [256]struct { id: i64, matrix: Matrix } = undefined;
        var count: usize = 0;
        var current = id;
        var result = identity;
        while (current != 0) {
            if (self.cache.get(current)) |cached| {
                result = cached;
                break;
            }
            if (count == pending.len or self.cache.count() >= 32768) return error.InvalidMeshPose;
            for (pending[0..count]) |entry| if (entry.id == current) return error.InvalidMeshPose;
            const object = try self.file.find(current);
            if (object.class != 4 or object.size < 68) return error.InvalidMeshPose;
            var header: [56]u8 = undefined;
            try self.file.read(object, 0, &header);
            const children = std.mem.readInt(u32, header[52..56], .little);
            if (children > (object.size - 68) / 12) return error.InvalidMeshPose;
            var parent: [12]u8 = undefined;
            try self.file.read(object, 56 + children * 12, &parent);
            if (std.mem.readInt(i32, parent[0..4], .little) != 0) return error.InvalidMeshPose;
            pending[count] = .{ .id = current, .matrix = try local(&header) };
            count += 1;
            current = std.mem.readInt(i64, parent[4..12], .little);
        }
        while (count != 0) {
            count -= 1;
            result = multiply(result, pending[count].matrix);
            try self.cache.put(pending[count].id, result);
        }
        return result;
    }
};

test "affine inverse preserves translated rotated and scaled points" {
    const matrix: Matrix = .{ .{ 0, -3, 0, 8 }, .{ 2, 0, 0, -4 }, .{ 0, 0, 5, 2 }, identity[3] };
    const value: Vector = .{ 1, 2, 3 };
    const restored = point(try inverse(matrix), point(matrix, value));
    for (value, restored) |expected, actual| try std.testing.expectApproxEqAbs(expected, actual, 1e-12);
    var singular = matrix;
    singular[2] = .{ 0, 0, 0, 0 };
    try std.testing.expectError(error.InvalidMeshPose, inverse(singular));
}

test "weighted skinning preserves translations and normalizes directions" {
    var translated = identity;
    translated[0][3] = 8;
    const matrix = try blend(&.{ identity, translated }, .{ 0.25, 0.75, 0, 0 }, .{ 0, 1, 0, 0 });
    try std.testing.expectEqual(@as(f64, 7), point(matrix, .{ 1, 2, 3 })[0]);
    const normal = try direction(matrix, .{ 0, 0, 4 });
    try std.testing.expectEqualSlices(f64, &.{ 0, 0, 1 }, &normal);
    try std.testing.expectError(error.InvalidMeshPose, blend(&.{identity}, .{ 1, 0, 0, 0 }, .{ 2, 0, 0, 0 }));
    try std.testing.expectError(error.InvalidMeshPose, blend(&.{identity}, .{ 0.5, 0, 0, 0 }, .{ 0, 0, 0, 0 }));
    try std.testing.expectError(error.InvalidMeshPose, direction(matrix, .{ 0, 0, 0 }));
}
