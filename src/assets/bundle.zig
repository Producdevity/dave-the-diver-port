const std = @import("std");
const lz4 = @import("lz4.zig");
const type_trees = @import("type_trees.zig");

pub const Change = struct { offset: u64, before: []const u8, after: []const u8 };
const max_info = 4 * 1024 * 1024;
const max_block = 8 * 1024 * 1024;

pub fn patch(allocator: std.mem.Allocator, source: std.fs.File, destination: std.fs.File, expected: [32]u8, changes: []const Change) !void {
    return rewrite(allocator, source, destination, expected, changes, false);
}

pub fn stripTypes(allocator: std.mem.Allocator, source: std.fs.File, destination: std.fs.File, expected: [32]u8) !void {
    return rewrite(allocator, source, destination, expected, &.{}, true);
}

pub fn patchAndStripTypes(allocator: std.mem.Allocator, source: std.fs.File, destination: std.fs.File, expected: [32]u8, changes: []const Change) !void {
    return rewrite(allocator, source, destination, expected, changes, true);
}

fn rewrite(allocator: std.mem.Allocator, source: std.fs.File, destination: std.fs.File, expected: [32]u8, patches: []const Change, strip_types: bool) !void {
    if (!std.mem.eql(u8, &try hash(source), &expected)) return error.UnsupportedGameVersion;
    try source.seekTo(0);
    var header: [256]u8 = undefined;
    var cursor = Cursor{ .bytes = header[0..try source.readAll(&header)] };
    if (!std.mem.eql(u8, try cursor.string(), "UnityFS") or try cursor.integer(u32) != 8)
        return error.UnsupportedBundle;
    _ = try cursor.string();
    _ = try cursor.string();
    const size_offset = cursor.position;
    const size = try cursor.integer(u64);
    const packed_info_size = try cursor.integer(u32);
    const info_size = try cursor.integer(u32);
    const flags = try cursor.integer(u32);
    const header_size = std.mem.alignForward(usize, cursor.position, 16);
    if (header_size > cursor.bytes.len or size != @as(u64, @intCast((try std.posix.fstat(source.handle)).size)) or
        packed_info_size > max_info or info_size > max_info or
        flags & ~@as(u32, 0x2ff) != 0 or flags & 0x40 == 0)
        return error.UnsupportedBundle;

    const packed_info = try allocator.alloc(u8, packed_info_size);
    defer allocator.free(packed_info);
    const info = try allocator.alloc(u8, info_size);
    defer allocator.free(info);
    if (size < header_size or packed_info_size > size - header_size) return error.InvalidBundle;
    const at_end = flags & 0x80 != 0;
    try source.seekTo(if (at_end) size - packed_info_size else header_size);
    try source.reader().readNoEof(packed_info);
    try decompress(packed_info, info, flags);

    cursor = .{ .bytes = info };
    _ = try cursor.take(16);
    const block_count = try cursor.integer(u32);
    const table = try cursor.take(try std.math.mul(usize, block_count, 10));
    const input_start = if (at_end) header_size else header_size + packed_info_size;
    const data_start = if (flags & 0x200 != 0) std.mem.alignForward(u64, input_start, 16) else input_start;
    const data_end = if (at_end) size - packed_info_size else size;
    if (data_start > data_end) return error.InvalidBundle;
    var packed_total: u64 = 0;
    var total: u64 = 0;
    var largest_compressed: u32 = 0;
    var largest_raw: u32 = 0;
    for (0..block_count) |index| {
        const block = readBlock(table[index * 10 ..][0..10]);
        if (block.raw > max_block or block.compressed > max_block or !supported(block.flags))
            return error.UnsupportedBundle;
        if (block.flags & 0x3f == 0 and block.raw != block.compressed) return error.InvalidBundle;
        packed_total += block.compressed;
        total += block.raw;
        largest_compressed = @max(largest_compressed, block.compressed);
        largest_raw = @max(largest_raw, block.raw);
    }
    if (packed_total != data_end - data_start) return error.InvalidBundle;
    var list = std.ArrayList(Change).init(allocator);
    defer {
        for (list.items) |change| {
            allocator.free(change.before);
            allocator.free(change.after);
        }
        list.deinit();
    }
    var metadata_total: usize = 0;
    const node_count = try cursor.integer(u32);
    for (0..node_count) |_| {
        const offset = try cursor.integer(u64);
        const length = try cursor.integer(u64);
        if (offset > total or length > total - offset) return error.InvalidBundle;
        const node_flags = try cursor.integer(u32);
        _ = try cursor.string();
        if (strip_types and node_flags & 4 != 0) {
            var prefix: [48]u8 = undefined;
            if (length < prefix.len) return error.TruncatedMetadata;
            try readRange(allocator, source, data_start, table, offset, &prefix);
            const metadata_size = std.mem.readInt(u32, prefix[20..24], .big);
            if (metadata_size > 4 * 1024 * 1024 or metadata_size + 48 > length) return error.InvalidMetadataSize;
            metadata_total += metadata_size + 48;
            if (metadata_total > 16 * 1024 * 1024) return error.InvalidMetadataSize;
            const before = try allocator.alloc(u8, metadata_size + 48);
            errdefer allocator.free(before);
            try readRange(allocator, source, data_start, table, offset, before);
            const after = try type_trees.strip(allocator, before);
            errdefer allocator.free(after);
            try list.append(.{ .offset = offset, .before = before, .after = after });
        }
    }
    var combined = std.ArrayList(Change).init(allocator);
    defer combined.deinit();
    if (strip_types) {
        try combined.appendSlice(list.items);
        try combined.appendSlice(patches);
    }
    const changes = if (strip_types) combined.items else patches;
    std.mem.sort(Change, combined.items, {}, struct {
        fn less(_: void, a: Change, b: Change) bool {
            return a.offset < b.offset;
        }
    }.less);
    if (strip_types and changes.len == 0) return error.MissingSerializedFile;
    if (cursor.position != info.len) return error.InvalidBundle;
    var previous_end: u64 = 0;
    for (changes) |change| {
        if (change.before.len == 0 or change.before.len != change.after.len or
            change.offset < previous_end or change.offset > total or change.before.len > total - change.offset)
            return error.InvalidPatch;
        previous_end = change.offset + change.before.len;
    }

    const compressed = try allocator.alloc(u8, largest_compressed);
    defer allocator.free(compressed);
    const raw = try allocator.alloc(u8, largest_raw);
    defer allocator.free(raw);
    // Keep the original block boundaries and resource bytes. Changed blocks are raw.
    @memset(info[0..16], 0);
    std.mem.writeInt(u32, header[size_offset + 8 ..][0..4], info_size, .big);
    std.mem.writeInt(u32, header[size_offset + 16 ..][0..4], (flags & 0x200) | 0x40, .big);
    try destination.writeAll(header[0..header_size]);
    try destination.writeAll(info);
    if (flags & 0x200 != 0) {
        const position = try destination.getPos();
        try destination.writer().writeByteNTimes(0, @intCast(std.mem.alignForward(u64, position, 16) - position));
    }
    try source.seekTo(data_start);
    var offset: u64 = 0;
    var change_index: usize = 0;
    for (0..block_count) |index| {
        const entry = info[20 + index * 10 ..][0..10];
        const block = readBlock(entry);
        try source.reader().readNoEof(compressed[0..block.compressed]);
        const block_end = offset + block.raw;
        if (change_index < changes.len and changes[change_index].offset < block_end) {
            try decompress(compressed[0..block.compressed], raw[0..block.raw], block.flags);
            while (change_index < changes.len and changes[change_index].offset < block_end) {
                const change = changes[change_index];
                const start = @max(offset, change.offset);
                const end = @min(block_end, change.offset + change.before.len);
                const bytes = raw[@intCast(start - offset)..@intCast(end - offset)];
                const from: usize = @intCast(start - change.offset);
                if (!std.mem.eql(u8, bytes, change.before[from..][0..bytes.len])) return error.PatchMismatch;
                @memcpy(bytes, change.after[from..][0..bytes.len]);
                if (end != change.offset + change.before.len) break;
                change_index += 1;
            }
            try destination.writeAll(raw[0..block.raw]);
            std.mem.writeInt(u32, entry[4..8], block.raw, .big);
            std.mem.writeInt(u16, entry[8..10], block.flags & ~@as(u16, 0x3f), .big);
        } else try destination.writeAll(compressed[0..block.compressed]);
        offset = block_end;
    }
    std.mem.writeInt(u64, header[size_offset..][0..8], try destination.getPos(), .big);
    try destination.pwriteAll(header[0..header_size], 0);
    try destination.pwriteAll(info, header_size);
    try destination.sync();
}

pub fn hash(file: std.fs.File) ![32]u8 {
    try file.seekTo(0);
    var buffer: [64 * 1024]u8 = undefined;
    var digest = std.crypto.hash.sha2.Sha256.init(.{});
    while (true) {
        const count = try file.read(&buffer);
        if (count == 0) break;
        digest.update(buffer[0..count]);
    }
    return digest.finalResult();
}

fn supported(flags: u32) bool {
    return switch (flags & 0x3f) {
        0, 2, 3 => true,
        else => false,
    };
}

fn decompress(input: []const u8, output: []u8, flags: u32) !void {
    switch (flags & 0x3f) {
        0 => {
            if (input.len != output.len) return error.InvalidBundle;
            @memcpy(output, input);
        },
        2, 3 => try lz4.decode(input, output),
        else => return error.UnsupportedBundle,
    }
}

const Block = struct { raw: u32, compressed: u32, flags: u16 };
fn readBlock(bytes: *const [10]u8) Block {
    return .{
        .raw = std.mem.readInt(u32, bytes[0..4], .big),
        .compressed = std.mem.readInt(u32, bytes[4..8], .big),
        .flags = std.mem.readInt(u16, bytes[8..10], .big),
    };
}

const Cursor = struct {
    bytes: []const u8,
    position: usize = 0,

    fn take(self: *Cursor, size: usize) ![]const u8 {
        if (size > self.bytes.len - self.position) return error.InvalidBundle;
        defer self.position += size;
        return self.bytes[self.position..][0..size];
    }

    fn integer(self: *Cursor, comptime T: type) !T {
        return std.mem.readInt(T, (try self.take(@sizeOf(T)))[0..@sizeOf(T)], .big);
    }

    fn string(self: *Cursor) ![]const u8 {
        const size = std.mem.indexOfScalar(u8, self.bytes[self.position..], 0) orelse return error.InvalidBundle;
        return (try self.take(size + 1))[0..size];
    }
};

fn readRange(allocator: std.mem.Allocator, source: std.fs.File, data_start: u64, table: []const u8, offset: u64, destination: []u8) !void {
    var packed_at = data_start;
    var raw_at: u64 = 0;
    var written: usize = 0;
    for (0..table.len / 10) |index| {
        const block = readBlock(table[index * 10 ..][0..10]);
        const end = raw_at + block.raw;
        if (raw_at < offset + destination.len and end > offset) {
            const compressed = try allocator.alloc(u8, block.compressed);
            defer allocator.free(compressed);
            const raw = try allocator.alloc(u8, block.raw);
            defer allocator.free(raw);
            try source.seekTo(packed_at);
            try source.reader().readNoEof(compressed);
            try decompress(compressed, raw, block.flags);
            const start = @max(raw_at, offset);
            const stop = @min(end, offset + destination.len);
            const n: usize = @intCast(stop - start);
            @memcpy(destination[written..][0..n], raw[@intCast(start - raw_at)..][0..n]);
            written += n;
        }
        packed_at += block.compressed;
        raw_at = end;
        if (written == destination.len) return;
    }
    return error.TruncatedMetadata;
}
