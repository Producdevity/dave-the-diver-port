const std = @import("std");
const archive = @import("bundle_source.zig");
const types = @import("type_trees.zig");
pub const Source = archive.Source;
pub const Object = struct { index: u32, id: i64, offset: u64, size: u32, class: i32 };

pub const File = struct {
    allocator: std.mem.Allocator,
    source: *Source,
    node: archive.Node,
    data_offset: u64,
    metadata_size: u32,
    objects: []Object,
    cached_data: ?[]u8 = null,

    pub fn open(allocator: std.mem.Allocator, source: *Source, node: archive.Node) !File {
        var header: [48]u8 = undefined;
        if (node.flags & 4 == 0 or node.length < header.len) return error.InvalidSerializedFile;
        try source.readAt(node.offset, &header);
        const metadata_size = std.mem.readInt(u32, header[20..24], .big);
        const data_offset = std.mem.readInt(u64, header[32..40], .big);
        if (metadata_size > 4 * 1024 * 1024 or metadata_size + 48 > node.length or data_offset > node.length or
            std.mem.readInt(u64, header[24..32], .big) != node.length) return error.InvalidSerializedFile;
        const original = try allocator.alloc(u8, 48 + metadata_size);
        defer allocator.free(original);
        try source.readAt(node.offset, original);
        const stripped = try types.strip(allocator, original);
        defer allocator.free(stripped);
        var cursor = Cursor{ .bytes = stripped[48..][0..std.mem.readInt(u32, stripped[20..24], .big)] };
        _ = try cursor.string();
        _ = try cursor.integer(i32);
        if (try cursor.integer(u8) != 0) return error.InvalidSerializedFile;
        const type_count = try cursor.integer(u32);
        if (type_count > 100000) return error.InvalidSerializedFile;
        const classes = try allocator.alloc(i32, type_count);
        defer allocator.free(classes);
        for (classes) |*class| {
            class.* = try cursor.integer(i32);
            _ = try cursor.take(3);
            _ = try cursor.take(if (class.* == 114) 32 else 16);
        }
        const count = try cursor.integer(u32);
        if (count > 1000000) return error.InvalidSerializedFile;
        const objects = try allocator.alloc(Object, count);
        errdefer allocator.free(objects);
        if (count != 0) try cursor.align4();
        for (objects, 0..) |*object, index| {
            object.* = .{ .index = @intCast(index), .id = try cursor.integer(i64), .offset = try cursor.integer(u64), .size = try cursor.integer(u32), .class = 0 };
            const type_index = try cursor.integer(u32);
            if (type_index >= classes.len or object.offset > node.length - data_offset or
                object.size > node.length - data_offset - object.offset or
                (index != 0 and objects[index - 1].id >= object.id)) return error.InvalidSerializedFile;
            object.class = classes[type_index];
        }
        return .{ .allocator = allocator, .source = source, .node = node, .data_offset = data_offset, .metadata_size = metadata_size, .objects = objects };
    }

    pub fn deinit(self: *File) void {
        if (self.cached_data) |data| self.allocator.free(data);
        self.allocator.free(self.objects);
    }

    pub fn cacheData(self: *File, maximum: usize) !void {
        if (self.cached_data != null) return;
        const size = self.node.length - self.data_offset;
        if (size > maximum) return error.InvalidSerializedFile;
        const data = try self.allocator.alloc(u8, @intCast(size));
        errdefer self.allocator.free(data);
        try self.source.readAt(self.node.offset + self.data_offset, data);
        self.cached_data = data;
    }

    pub fn find(self: *const File, id: i64) !Object {
        var low: usize = 0;
        var high = self.objects.len;
        while (low < high) {
            const mid = low + (high - low) / 2;
            const object = self.objects[mid];
            if (object.id == id) return object;
            if (object.id < id) low = mid + 1 else high = mid;
        }
        return error.MissingObject;
    }

    pub fn read(self: *File, object: Object, offset: u32, destination: []u8) !void {
        if (offset > object.size or destination.len > object.size - offset) return error.InvalidRange;
        if (self.cached_data) |data| {
            if (object.offset > data.len or object.size > data.len - object.offset) return error.InvalidRange;
            @memcpy(destination, data[@intCast(object.offset + offset)..][0..destination.len]);
        } else try self.source.readAt(self.node.offset + self.data_offset + object.offset + offset, destination);
    }
};

const Cursor = struct {
    bytes: []const u8,
    position: usize = 0,
    fn take(self: *Cursor, count: usize) ![]const u8 {
        if (count > self.bytes.len - self.position) return error.InvalidSerializedFile;
        defer self.position += count;
        return self.bytes[self.position..][0..count];
    }
    fn integer(self: *Cursor, comptime T: type) !T {
        return std.mem.readInt(T, (try self.take(@sizeOf(T)))[0..@sizeOf(T)], .little);
    }
    fn string(self: *Cursor) !void {
        const count = std.mem.indexOfScalar(u8, self.bytes[self.position..], 0) orelse return error.InvalidSerializedFile;
        _ = try self.take(count + 1);
    }
    fn align4(self: *Cursor) !void {
        _ = try self.take(std.mem.alignForward(usize, self.position, 4) - self.position);
    }
};
