const std = @import("std");
const Allocator = std.mem.Allocator;
const Entry = struct { name: []const u8, data: []const u8, size: usize, crc: u32, method: std.zip.CompressionMethod };
const Graph = struct { width: usize, depth: usize, low: usize, high: usize, json: []u8 };
fn word(comptime T: type, data: []const u8, offset: usize) !T {
    if (offset > data.len or @sizeOf(T) > data.len - offset) return error.Truncated;
    return std.mem.readInt(T, data[offset..][0..@sizeOf(T)], .little);
}
fn unpack(a: Allocator, entry: Entry) ![]u8 {
    if (entry.size > 16 * 1024 * 1024) return error.TooLarge;
    const output = try a.alloc(u8, entry.size);
    errdefer a.free(output);
    var input = std.io.fixedBufferStream(entry.data);
    var out = std.io.fixedBufferStream(output);
    const crc = try std.zip.decompress(entry.method, entry.size, input.reader(), out.writer());
    if (crc != entry.crc or out.pos != output.len) return error.BadCrc;
    return output;
}
fn field(value: *std.json.Value, name: []const u8) !*std.json.Value {
    if (value.* != .object) return error.InvalidGraph;
    return value.object.getPtr(name) orelse error.InvalidGraph;
}
fn number(v: std.json.Value) !f64 {
    const n: f64 = switch (v) {
        .float => v.float,
        .integer => @floatFromInt(v.integer),
        else => return error.InvalidGraph,
    };
    if (!std.math.isFinite(n)) return error.InvalidGraph;
    return n;
}
fn dimension(n: f64) !usize {
    if (!std.math.isFinite(n) or n < 1 or n > 2000000 or n != @round(n)) return error.InvalidGraph;
    return @intFromFloat(n);
}
fn graph(a: Allocator, bytes: []const u8, bottom: u32, top: u32) !Graph {
    var parsed = try std.json.parseFromSlice(std.json.Value, a, bytes, .{ .allocate = .alloc_always });
    defer parsed.deinit();
    const root = &parsed.value;
    const node = try number((try field(root, "nodeSize")).*);
    if (node != 0.5 and node != 1 and node != 2.5) return error.UnsupportedGraph;
    const jump = try field(root, "useJumpPointSearch");
    if (jump.* != .bool or jump.bool) return error.UnsupportedGraph;
    const rotation = try field(root, "rotation");
    if (try number((try field(rotation, "x")).*) != -90 or try number((try field(rotation, "y")).*) != 270 or try number((try field(rotation, "z")).*) != 90) return error.UnsupportedGraph;
    const size = try field(root, "unclampedSize");
    const height = try field(size, "y");
    const width = try dimension(try number((try field(size, "x")).*) / node);
    const depth = try dimension(try number(height.*) / node);
    if (width * depth > 2000000) return error.TooLarge;
    const low: usize = @intFromFloat(@as(f64, @floatFromInt(bottom)) / node);
    const cut_top: usize = @intFromFloat(@as(f64, @floatFromInt(top)) / node);
    if (low >= depth or cut_top >= depth - low) return error.InvalidWindow;
    const center_y = try field(try field(root, "center"), "y");
    center_y.* = .{ .float = try number(center_y.*) + (@as(f64, @floatFromInt(bottom)) - @as(f64, @floatFromInt(top))) / 2 };
    height.* = .{ .float = try number(height.*) - @as(f64, @floatFromInt(bottom)) - @as(f64, @floatFromInt(top)) };
    return .{ .width = width, .depth = depth, .low = low, .high = depth - cut_top, .json = try std.json.stringifyAlloc(a, root.*, .{}) };
}
fn find(entries: []const Entry, name: []const u8) !Entry {
    for (entries) |entry| if (std.mem.eql(u8, entry.name, name)) return entry;
    return error.MissingEntry;
}
const Archive = struct {
    data: std.ArrayList(u8),
    central: std.ArrayList(u8),
    count: u16 = 0,
    fn add(self: *Archive, a: Allocator, name: []const u8, data: []const u8) !void {
        var compressed = std.ArrayList(u8).init(a);
        defer compressed.deinit();
        var input = std.io.fixedBufferStream(data);
        try std.compress.flate.compress(input.reader(), compressed.writer(), .{ .level = .fast });
        const offset: u32 = @intCast(self.data.items.len);
        const crc = std.hash.Crc32.hash(data);
        var local = std.mem.zeroes(std.zip.LocalFileHeader);
        local.signature = std.zip.local_file_header_sig;
        local.version_needed_to_extract = 20;
        local.compression_method = .deflate;
        local.crc32 = crc;
        local.compressed_size = @intCast(compressed.items.len);
        local.uncompressed_size = @intCast(data.len);
        local.filename_len = @intCast(name.len);
        try self.data.writer().writeStructEndian(local, .little);
        try self.data.appendSlice(name);
        try self.data.appendSlice(compressed.items);
        var central = std.mem.zeroes(std.zip.CentralDirectoryFileHeader);
        central.signature = std.zip.central_file_header_sig;
        central.version_made_by = 20;
        central.version_needed_to_extract = 20;
        central.compression_method = .deflate;
        central.crc32 = crc;
        central.compressed_size = local.compressed_size;
        central.uncompressed_size = local.uncompressed_size;
        central.filename_len = local.filename_len;
        central.local_file_header_offset = offset;
        try self.central.writer().writeStructEndian(central, .little);
        try self.central.appendSlice(name);
        self.count += 1;
    }
    fn finish(self: *Archive) ![]u8 {
        var end = std.mem.zeroes(std.zip.EndRecord);
        end.signature = std.zip.end_record_sig;
        end.record_count_disk = self.count;
        end.record_count_total = self.count;
        end.central_directory_offset = @intCast(self.data.items.len);
        end.central_directory_size = @intCast(self.central.items.len);
        try self.data.appendSlice(self.central.items);
        try self.data.writer().writeStructEndian(end, .little);
        return self.data.toOwnedSlice();
    }
};
pub fn crop(a: Allocator, source: []const u8, bottom: u32, top: u32) ![]u8 {
    if (source.len > 16 * 1024 * 1024 or bottom > 10000 or top > 10000 or bottom % 5 != 0 or top % 5 != 0) return error.InvalidWindow;
    var input = std.io.fixedBufferStream(source);
    var it = try std.zip.Iterator(@TypeOf(input.seekableStream())).init(input.seekableStream());
    if (it.cd_record_count != 21) return error.UnsupportedArchive;
    var entries: [21]Entry = undefined;
    var count: usize = 0;
    while (try it.next()) |e| {
        if (count == entries.len) return error.InvalidArchive;
        if (e.filename_len == 0 or e.filename_len > 64 or e.uncompressed_size > 16 * 1024 * 1024) return error.TooLarge;
        const name_at = e.header_zip_offset + 46;
        if (name_at > source.len or e.filename_len > source.len - name_at) return error.Truncated;
        const name = source[name_at..][0..e.filename_len];
        for (entries[0..count]) |old| if (std.mem.eql(u8, old.name, name)) return error.DuplicateEntry;
        if (try word(u32, source, e.file_offset) != 0x04034b50 or try word(u16, source, e.file_offset + 26) != name.len or try word(u16, source, e.file_offset + 8) != @intFromEnum(e.compression_method)) return error.InvalidArchive;
        const local_name = e.file_offset + 30;
        if (local_name > source.len or name.len > source.len - local_name or !std.mem.eql(u8, source[local_name..][0..name.len], name)) return error.InvalidArchive;
        const at = local_name + name.len + try word(u16, source, e.file_offset + 28);
        if (at > source.len or e.compressed_size > source.len - at) return error.Truncated;
        entries[count] = .{ .name = name, .data = source[at..][0..e.compressed_size], .size = e.uncompressed_size, .crc = e.crc32, .method = e.compression_method };
        count += 1;
    }
    if (count != entries.len) return error.InvalidArchive;
    var graphs: [6]Graph = undefined;
    var graph_count: usize = 0;
    defer for (graphs[0..graph_count]) |g| a.free(g.json);
    var old_total: usize = 0;
    var new_total: usize = 0;
    for (&graphs, 0..) |*g, i| {
        var name_buf: [40]u8 = undefined;
        const name = try std.fmt.bufPrint(&name_buf, "graph{d}.json", .{i});
        const bytes = try unpack(a, try find(&entries, name));
        defer a.free(bytes);
        g.* = try graph(a, bytes, bottom, top);
        graph_count += 1;
        old_total += g.width * g.depth;
        new_total += g.width * (g.high - g.low);
    }
    var archive = Archive{ .data = std.ArrayList(u8).init(a), .central = std.ArrayList(u8).init(a) };
    defer archive.data.deinit();
    defer archive.central.deinit();
    for (entries) |entry| {
        const bytes = try unpack(a, entry);
        defer a.free(bytes);
        var output: []const u8 = bytes;
        if (std.mem.eql(u8, entry.name, "node_link2.binary")) {
            if (bytes.len != 4 or try word(u32, bytes, 0) != 0) return error.UnsupportedLinks;
        } else if (std.mem.eql(u8, entry.name, "graph_references.binary")) {
            if (bytes.len != 4 * (old_total + 1) or try word(u32, bytes, 0) != old_total) return error.InvalidReferences;
            for (0..old_total) |i| if (try word(u32, bytes, 4 + i * 4) != i + 1) return error.InvalidReferences;
            std.mem.writeInt(u32, bytes[0..4], @intCast(new_total), .little);
            output = bytes[0 .. 4 * (new_total + 1)];
        } else if (std.mem.startsWith(u8, entry.name, "graph") and entry.name.len > 6 and entry.name[5] >= '0' and entry.name[5] <= '5') {
            const g = graphs[entry.name[5] - '0'];
            const n = g.width * (g.high - g.low);
            const suffix = entry.name[6..];
            if (std.mem.eql(u8, suffix, ".json")) {
                output = g.json;
            } else if (std.mem.eql(u8, suffix, "_references.binary")) {
                if (bytes.len != 4 * g.width * g.depth) return error.InvalidReferences;
                for (bytes) |v| if (v != 255) return error.UnsupportedLinks;
                output = bytes[0 .. 4 * n];
            } else if (std.mem.eql(u8, suffix, "_extra.binary")) {
                if (bytes.len != 4 + 22 * g.width * g.depth or try word(u32, bytes, 0) != g.width * g.depth) return error.InvalidNodes;
                const selected = bytes[22 * g.low * g.width ..][0 .. 4 + 22 * n];
                std.mem.writeInt(u32, selected[0..4], @intCast(n), .little);
                for ([2]usize{ 0, g.high - g.low - 1 }, 0..) |row, edge| {
                    if ((edge == 0 and bottom == 0) or (edge == 1 and top == 0)) continue;
                    const mask: u16 = if (edge == 0) 0x91 else 0x64;
                    for (0..g.width) |col| {
                        const at = 4 + 22 * (row * g.width + col) + 20;
                        const flags = try word(u16, selected, at);
                        std.mem.writeInt(u16, selected[at..][0..2], (flags & ~mask) | 0x400, .little);
                    }
                }
                output = selected;
            } else return error.UnsupportedEntry;
        } else if (!std.mem.eql(u8, entry.name, "meta.json")) return error.UnsupportedEntry;
        try archive.add(a, entry.name, output);
    }
    return archive.finish();
}
pub export fn dave_navigation_crop(source: [*]const u8, size: usize, bottom: u32, top: u32, output: *?[*]u8, length: *usize) bool {
    output.* = null;
    length.* = 0;
    const result = crop(std.heap.page_allocator, source[0..size], bottom, top) catch |err| {
        std.debug.print("Navigation conversion failed: {s}\n", .{@errorName(err)});
        return false;
    };
    output.* = result.ptr;
    length.* = result.len;
    return true;
}
pub export fn dave_navigation_free(data: [*]u8, size: usize) void {
    std.heap.page_allocator.free(data[0..size]);
}

const FixtureFault = enum { none, graph_rotation, node_count, node_reference, cross_link, duplicate };
fn fixture(a: Allocator, fault: FixtureFault) ![]u8 {
    var archive = Archive{ .data = std.ArrayList(u8).init(a), .central = std.ArrayList(u8).init(a) };
    defer archive.data.deinit();
    defer archive.central.deinit();
    for (0..6) |i| {
        var name_buf: [40]u8 = undefined;
        const json = try std.fmt.allocPrint(a,
            \\{{"nodeSize":1,"useJumpPointSearch":false,"rotation":{{"x":-90,"y":270,"z":{d}}},"unclampedSize":{{"x":2,"y":20}},"center":{{"x":7,"y":-10,"z":3}},"custom":"preserved"}}
        , .{@as(u32, if (fault == .graph_rotation) 0 else 90)});
        defer a.free(json);
        try archive.add(a, try std.fmt.bufPrint(&name_buf, "graph{d}.json", .{i}), json);
        var nodes: [4 + 40 * 22]u8 = undefined;
        std.mem.writeInt(u32, nodes[0..4], if (fault == .node_count) 39 else 40, .little);
        for (0..40) |n| {
            const at = 4 + n * 22;
            for (0..20) |k| nodes[at + k] = @truncate(n * 31 + k * 7 + i);
            std.mem.writeInt(u16, nodes[at..][20..22], 0x2ff, .little);
        }
        try archive.add(a, try std.fmt.bufPrint(&name_buf, "graph{d}_extra.binary", .{i}), &nodes);
        var refs = [_]u8{255} ** (40 * 4);
        if (fault == .cross_link) refs[0] = 0;
        try archive.add(a, try std.fmt.bufPrint(&name_buf, "graph{d}_references.binary", .{i}), &refs);
    }
    var refs: [4 * 241]u8 = undefined;
    std.mem.writeInt(u32, refs[0..4], 240, .little);
    for (0..240) |i| std.mem.writeInt(u32, refs[4 + 4 * i ..][0..4], @intCast(i + 1), .little);
    if (fault == .node_reference) std.mem.writeInt(u32, refs[4..8], 2, .little);
    try archive.add(a, "graph_references.binary", &refs);
    try archive.add(a, "node_link2.binary", &.{ 0, 0, 0, 0 });
    try archive.add(a, if (fault == .duplicate) "node_link2.binary" else "meta.json", "{\"version\":\"fixture\"}");
    return archive.finish();
}
fn fixtureEntry(a: Allocator, source: []const u8, name: []const u8) ![]u8 {
    var input = std.io.fixedBufferStream(source);
    var it = try std.zip.Iterator(@TypeOf(input.seekableStream())).init(input.seekableStream());
    while (try it.next()) |e| {
        const at = e.header_zip_offset + 46;
        if (!std.mem.eql(u8, source[at..][0..e.filename_len], name)) continue;
        const body = e.file_offset + 30 + e.filename_len + try word(u16, source, e.file_offset + 28);
        return unpack(a, .{ .name = name, .data = source[body..][0..e.compressed_size], .size = e.uncompressed_size, .crc = e.crc32, .method = e.compression_method });
    }
    return error.MissingEntry;
}
test "cropping preserves interior nodes, metadata and the source archive" {
    const a = std.testing.allocator;
    const source = try fixture(a, .none);
    defer a.free(source);
    const original = try a.dupe(u8, source);
    defer a.free(original);
    const cropped = try crop(a, source, 5, 5);
    defer a.free(cropped);
    try std.testing.expectEqualSlices(u8, original, source);
    for (0..6) |i| {
        var name_buf: [40]u8 = undefined;
        const name = try std.fmt.bufPrint(&name_buf, "graph{d}_extra.binary", .{i});
        const before = try fixtureEntry(a, source, name);
        defer a.free(before);
        const after = try fixtureEntry(a, cropped, name);
        defer a.free(after);
        try std.testing.expectEqual(@as(usize, 444), after.len);
        try std.testing.expectEqual(@as(u32, 20), try word(u32, after, 0));
        for (0..20) |n| {
            const at = 4 + n * 22;
            try std.testing.expectEqualSlices(u8, before[4 + (n + 10) * 22 ..][0..20], after[at..][0..20]);
            const expected: u16 = if (n < 2) 0x66e else if (n >= 18) 0x69b else 0x2ff;
            try std.testing.expectEqual(expected, try word(u16, after, at + 20));
        }
        const json = try fixtureEntry(a, cropped, try std.fmt.bufPrint(&name_buf, "graph{d}.json", .{i}));
        defer a.free(json);
        var parsed = try std.json.parseFromSlice(std.json.Value, a, json, .{});
        defer parsed.deinit();
        const root = &parsed.value;
        try std.testing.expectEqual(@as(f64, 10), try number((try field(try field(root, "unclampedSize"), "y")).*));
        try std.testing.expectEqual(@as(f64, -10), try number((try field(try field(root, "center"), "y")).*));
        try std.testing.expectEqualStrings("preserved", (try field(root, "custom")).string);
        const refs = try fixtureEntry(a, cropped, try std.fmt.bufPrint(&name_buf, "graph{d}_references.binary", .{i}));
        defer a.free(refs);
        try std.testing.expectEqual(@as(usize, 80), refs.len);
        for (refs) |v| try std.testing.expectEqual(@as(u8, 255), v);
    }
    const refs = try fixtureEntry(a, cropped, "graph_references.binary");
    defer a.free(refs);
    try std.testing.expectEqual(@as(usize, 484), refs.len);
    try std.testing.expectEqual(@as(u32, 120), try word(u32, refs, 0));
    for (0..120) |i| try std.testing.expectEqual(@as(u32, @intCast(i + 1)), try word(u32, refs, 4 + i * 4));
    const metadata = try fixtureEntry(a, cropped, "meta.json");
    defer a.free(metadata);
    try std.testing.expectEqualStrings("{\"version\":\"fixture\"}", metadata);
}
test "an uncut archive preserves node bytes and asymmetric cropping shifts the center" {
    const a = std.testing.allocator;
    const source = try fixture(a, .none);
    defer a.free(source);
    const uncut = try crop(a, source, 0, 0);
    defer a.free(uncut);
    const before = try fixtureEntry(a, source, "graph0_extra.binary");
    defer a.free(before);
    const after = try fixtureEntry(a, uncut, "graph0_extra.binary");
    defer a.free(after);
    try std.testing.expectEqualSlices(u8, before, after);
    const cropped = try crop(a, source, 5, 0);
    defer a.free(cropped);
    const json = try fixtureEntry(a, cropped, "graph0.json");
    defer a.free(json);
    var parsed = try std.json.parseFromSlice(std.json.Value, a, json, .{});
    defer parsed.deinit();
    try std.testing.expectEqual(@as(f64, -7.5), try number((try field(try field(&parsed.value, "center"), "y")).*));
}
test "unsupported graphs and malformed node references are rejected without changing the source" {
    const a = std.testing.allocator;
    for ([_]FixtureFault{ .graph_rotation, .node_count, .node_reference, .cross_link, .duplicate }) |fault| {
        const source = try fixture(a, fault);
        defer a.free(source);
        const original = try a.dupe(u8, source);
        defer a.free(original);
        const result = crop(a, source, 5, 5);
        if (result) |bytes| {
            a.free(bytes);
            return error.InvalidFixtureAccepted;
        } else |_| {}
        try std.testing.expectEqualSlices(u8, original, source);
    }
    const source = try fixture(a, .none);
    defer a.free(source);
    try std.testing.expectError(error.InvalidWindow, crop(a, source, 1, 0));
    try std.testing.expectError(error.InvalidWindow, crop(a, source, 20, 0));
    if (crop(a, source[0 .. source.len - 22], 5, 5)) |bytes| {
        a.free(bytes);
        return error.TruncatedArchiveAccepted;
    } else |_| {}
}
