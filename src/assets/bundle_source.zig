const std = @import("std");
const bundle = @import("bundle.zig");

pub const Node = struct { offset: u64, length: u64, flags: u32, name: []const u8 };
const Block = struct { raw_offset: u64, file_offset: u64, raw: u32, size: u32, flags: u16 };
const max_info = 4 * 1024 * 1024;
const max_block = 8 * 1024 * 1024;

pub const Source = struct {
    allocator: std.mem.Allocator,
    file: std.fs.File,
    header: [256]u8,
    header_size: usize,
    size_offset: usize,
    flags: u32,
    info: []u8,
    blocks: []Block,
    nodes: []Node,
    total: u64,
    encoded: []u8,
    decoded: []u8,
    cached: usize = std.math.maxInt(usize),

    pub fn open(allocator: std.mem.Allocator, file: std.fs.File, expected: [32]u8) !Source {
        if (!std.mem.eql(u8, &try bundle.hash(file), &expected)) return error.UnsupportedGameVersion;
        return openUnverified(allocator, file);
    }

    /// For callers that verify every range they read instead of the whole archive.
    pub fn openUnverified(allocator: std.mem.Allocator, file: std.fs.File) !Source {
        var header: [256]u8 = undefined;
        try file.seekTo(0);
        var cursor = Cursor{ .bytes = header[0..try file.readAll(&header)] };
        if (!std.mem.eql(u8, try cursor.string(), "UnityFS") or try cursor.integer(u32) != 8)
            return error.UnsupportedBundle;
        _ = try cursor.string();
        _ = try cursor.string();
        const size_offset = cursor.position;
        const size = try cursor.integer(u64);
        const encoded_size = try cursor.integer(u32);
        const info_size = try cursor.integer(u32);
        const flags = try cursor.integer(u32);
        const header_size = std.mem.alignForward(usize, cursor.position, 16);
        const file_size = (try std.posix.fstat(file.handle)).size;
        if (header_size > cursor.bytes.len or file_size < 0 or size != @as(u64, @intCast(file_size)) or size < header_size or
            encoded_size > size - header_size or encoded_size > max_info or info_size > max_info or
            flags & ~@as(u32, 0x2ff) != 0 or flags & 0x40 == 0)
            return error.InvalidBundle;
        const encoded_info = try allocator.alloc(u8, encoded_size);
        defer allocator.free(encoded_info);
        const info = try allocator.alloc(u8, info_size);
        errdefer allocator.free(info);
        const at_end = flags & 0x80 != 0;
        try file.seekTo(if (at_end) size - encoded_size else header_size);
        try file.reader().readNoEof(encoded_info);
        try bundle.decodeBlock(encoded_info, info, flags);
        cursor = .{ .bytes = info };
        _ = try cursor.take(16);
        const count = try cursor.integer(u32);
        if (count > max_info / 10) return error.InvalidBundle;
        const blocks = try allocator.alloc(Block, count);
        errdefer allocator.free(blocks);
        const start = if (at_end) header_size else header_size + encoded_size;
        var file_at: u64 = if (flags & 0x200 != 0) std.mem.alignForward(u64, start, 16) else start;
        const end = if (at_end) size - encoded_size else size;
        var raw_at: u64 = 0;
        var largest_encoded: u32 = 0;
        var largest_raw: u32 = 0;
        for (blocks) |*block| {
            const raw = try cursor.integer(u32);
            const compressed = try cursor.integer(u32);
            const compression = try cursor.integer(u16);
            if (raw == 0 or raw > max_block or compressed > max_block or file_at > end or compressed > end - file_at)
                return error.InvalidBundle;
            switch (compression & 63) {
                0 => if (raw != compressed) return error.InvalidBundle,
                2, 3 => {},
                else => return error.UnsupportedBundle,
            }
            block.* = .{ .raw_offset = raw_at, .file_offset = file_at, .raw = raw, .size = compressed, .flags = compression };
            raw_at += raw;
            file_at += compressed;
            largest_encoded = @max(largest_encoded, compressed);
            largest_raw = @max(largest_raw, raw);
        }
        if (file_at != end or raw_at > 16 * 1024 * 1024 * 1024) return error.InvalidBundle;
        const node_count = try cursor.integer(u32);
        if (node_count == 0 or node_count > 4096) return error.InvalidBundle;
        const nodes = try allocator.alloc(Node, node_count);
        errdefer allocator.free(nodes);
        for (nodes) |*node| {
            node.* = .{ .offset = try cursor.integer(u64), .length = try cursor.integer(u64), .flags = try cursor.integer(u32), .name = try cursor.string() };
            if (node.offset > raw_at or node.length > raw_at - node.offset or node.name.len == 0 or node.name.len > 255)
                return error.InvalidBundle;
        }
        if (cursor.position != info.len) return error.InvalidBundle;
        const encoded = try allocator.alloc(u8, largest_encoded);
        errdefer allocator.free(encoded);
        const decoded = try allocator.alloc(u8, largest_raw);
        return .{ .allocator = allocator, .file = file, .header = header, .header_size = header_size, .size_offset = size_offset, .flags = flags, .info = info, .blocks = blocks, .nodes = nodes, .total = raw_at, .encoded = encoded, .decoded = decoded };
    }

    pub fn deinit(self: *Source) void {
        self.allocator.free(self.decoded);
        self.allocator.free(self.encoded);
        self.allocator.free(self.nodes);
        self.allocator.free(self.blocks);
        self.allocator.free(self.info);
    }

    pub fn readAt(self: *Source, offset: u64, destination: []u8) !void {
        if (offset > self.total or destination.len > self.total - offset) return error.InvalidRange;
        var position = offset;
        var written: usize = 0;
        while (written < destination.len) {
            var low: usize = 0;
            var high = self.blocks.len;
            while (low < high) {
                const mid = low + (high - low) / 2;
                if (self.blocks[mid].raw_offset + self.blocks[mid].raw <= position) low = mid + 1 else high = mid;
            }
            if (low == self.blocks.len) return error.InvalidRange;
            const block = self.blocks[low];
            if (self.cached != low) {
                try self.file.seekTo(block.file_offset);
                try self.file.reader().readNoEof(self.encoded[0..block.size]);
                try bundle.decodeBlock(self.encoded[0..block.size], self.decoded[0..block.raw], block.flags);
                self.cached = low;
            }
            const at: usize = @intCast(position - block.raw_offset);
            const count = @min(destination.len - written, block.raw - at);
            @memcpy(destination[written..][0..count], self.decoded[at..][0..count]);
            position += count;
            written += count;
        }
    }
};

const Cursor = struct {
    bytes: []const u8,
    position: usize = 0,
    fn take(self: *Cursor, count: usize) ![]const u8 {
        if (count > self.bytes.len - self.position) return error.InvalidBundle;
        defer self.position += count;
        return self.bytes[self.position..][0..count];
    }
    fn integer(self: *Cursor, comptime T: type) !T {
        return std.mem.readInt(T, (try self.take(@sizeOf(T)))[0..@sizeOf(T)], .big);
    }
    fn string(self: *Cursor) ![]const u8 {
        const count = std.mem.indexOfScalar(u8, self.bytes[self.position..], 0) orelse return error.InvalidBundle;
        defer self.position += 1;
        return self.take(count);
    }
};
