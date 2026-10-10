const std = @import("std");
const lz4 = @import("lz4.zig");
pub const Source = @import("bundle_source.zig").Source;

pub const Part = union(enum) {
    copy: struct { offset: u64, length: u64 },
    file: struct { source: std.fs.File, offset: u64, length: u64 },
    literal: []const u8,
    zeros: u64,
    fn length(self: Part) u64 {
        return switch (self) {
            .copy => |part| part.length,
            .file => |part| part.length,
            .literal => |part| part.len,
            .zeros => |count| count,
        };
    }
};
pub const Node = struct { name: []const u8, flags: u32, parts: []const Part };
const block_size = 64 * 1024;
const max_info = 4 * 1024 * 1024;

pub fn rebuild(allocator: std.mem.Allocator, source: *Source, output: std.fs.File, nodes: []const Node) !void {
    if (source.file.handle == output.handle or (try std.posix.fstat(output.handle)).size != 0 or nodes.len == 0 or nodes.len > 4096)
        return error.InvalidBundle;
    var total: u64 = 0;
    var directory_size: usize = 4;
    var part_count: usize = 0;
    for (nodes, 0..) |node, index| {
        if (node.name.len == 0 or node.name.len > 255 or std.mem.indexOfScalar(u8, node.name, 0) != null)
            return error.InvalidBundle;
        for (nodes[0..index]) |previous| if (std.mem.eql(u8, node.name, previous.name)) return error.InvalidBundle;
        directory_size += 21 + node.name.len;
        part_count = try std.math.add(usize, part_count, node.parts.len);
        if (part_count > 1000000) return error.InvalidBundle;
        for (node.parts) |part| {
            switch (part) {
                .copy => |copy| if (copy.offset > source.total or copy.length > source.total - copy.offset) return error.InvalidRange,
                .file => |copy| {
                    const size = (try std.posix.fstat(copy.source.handle)).size;
                    if (copy.source.handle == output.handle or size < 0 or copy.offset > @as(u64, @intCast(size)) or
                        copy.length > @as(u64, @intCast(size)) - copy.offset) return error.InvalidRange;
                },
                .literal => |bytes| if (bytes.len > max_info) return error.InvalidRange,
                .zeros => {},
            }
            total = try std.math.add(u64, total, part.length());
            if (total > 16 * 1024 * 1024 * 1024) return error.InvalidBundle;
        }
    }
    const block_count: usize = @intCast(std.math.divCeil(u64, total, block_size) catch unreachable);
    const info_size = 20 + block_count * 10 + directory_size;
    if (info_size > max_info) return error.InvalidBundle;
    const info = try allocator.alloc(u8, info_size);
    defer allocator.free(info);
    @memset(info, 0);
    std.mem.writeInt(u32, info[16..20], @intCast(block_count), .big);
    const entries = info[20..][0 .. block_count * 10];
    var directory = std.io.fixedBufferStream(info[20 + entries.len ..]);
    const writer = directory.writer();
    try writer.writeInt(u32, @intCast(nodes.len), .big);
    var node_offset: u64 = 0;
    for (nodes) |node| {
        var size: u64 = 0;
        for (node.parts) |part| size += part.length();
        try writer.writeInt(u64, node_offset, .big);
        try writer.writeInt(u64, size, .big);
        try writer.writeInt(u32, node.flags, .big);
        try writer.writeAll(node.name);
        try writer.writeByte(0);
        node_offset += size;
    }
    var header = source.header;
    const at = source.size_offset;
    std.mem.writeInt(u64, header[at..][0..8], 0, .big);
    std.mem.writeInt(u32, header[at + 8 ..][0..4], @intCast(info_size), .big);
    std.mem.writeInt(u32, header[at + 12 ..][0..4], @intCast(info_size), .big);
    std.mem.writeInt(u32, header[at + 16 ..][0..4], (source.flags & 0x200) | 0x40, .big);
    try output.seekTo(0);
    try output.writeAll(header[0..source.header_size]);
    try output.writeAll(info);
    if (source.flags & 0x200 != 0) {
        const pos = try output.getPos();
        try output.writer().writeByteNTimes(0, @intCast(std.mem.alignForward(u64, pos, 16) - pos));
    }
    var blocks = Blocks{ .output = output, .entries = entries };
    for (nodes) |node| for (node.parts) |part| {
        var done: u64 = 0;
        while (done < part.length()) {
            const count: usize = @intCast(@min(part.length() - done, blocks.raw.len - blocks.used));
            const buffer = blocks.raw[blocks.used..][0..count];
            switch (part) {
                .copy => |copy| try source.readAt(copy.offset + done, buffer),
                .file => |copy| if (try copy.source.preadAll(buffer, copy.offset + done) != buffer.len) return error.EndOfStream,
                .literal => |bytes| @memcpy(buffer, bytes[@intCast(done)..][0..count]),
                .zeros => @memset(buffer, 0),
            }
            blocks.used += count;
            done += count;
            if (blocks.used == blocks.raw.len) try blocks.flush();
        }
    };
    try blocks.flush();
    if (blocks.count != block_count) return error.InvalidBundle;
    std.mem.writeInt(u64, header[at..][0..8], try output.getPos(), .big);
    try output.pwriteAll(header[0..source.header_size], 0);
    try output.pwriteAll(info, source.header_size);
    try output.sync();
}

const Blocks = struct {
    output: std.fs.File,
    entries: []u8,
    raw: [block_size]u8 = undefined,
    encoded: [block_size + block_size / 255 + 16]u8 = undefined,
    used: usize = 0,
    count: usize = 0,
    fn flush(self: *Blocks) !void {
        if (self.used == 0) return;
        const encoded = try lz4.encode(self.raw[0..self.used], &self.encoded);
        const smaller = encoded.len < self.used;
        const bytes = if (smaller) encoded else self.raw[0..self.used];
        try self.output.writeAll(bytes);
        const entry = self.entries[self.count * 10 ..][0..10];
        std.mem.writeInt(u32, entry[0..4], @intCast(self.used), .big);
        std.mem.writeInt(u32, entry[4..8], @intCast(bytes.len), .big);
        std.mem.writeInt(u16, entry[8..10], if (smaller) 2 else 0, .big);
        self.count += 1;
        self.used = 0;
    }
};
