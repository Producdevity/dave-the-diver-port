const std = @import("std");
const Allocator = std.mem.Allocator;
const Entry = struct { name: []const u8, data: []const u8, size: usize, crc: u32, method: std.zip.CompressionMethod };
const Graph = struct { width: usize, depth: usize, low: usize, high: usize, coarse: bool, json: []u8 };

// Grid node records are Penalty, Flags, Int3 position and gridFlags (A* GridNode.SerializeNode).
const node_bytes = 22;
// gridFlags: bits 0-7 connect to neighbours (x, z) offsets below, 0x100 walkable before erosion, 0x400 edge.
const neighbour_x = [8]i8{ 0, 1, 0, -1, 1, 1, -1, -1 };
const neighbour_z = [8]i8{ -1, 0, 1, 0, -1, 1, 1, -1 };

/// Merges each 2x2 block of 0.5 m grid nodes into one 1 m node. A coarse node is walkable only when all
/// four fine nodes are, and connects in a direction only if a fine connection crosses that block edge.
fn coarsen(a: Allocator, fine: []const u8, width: usize, rows: usize) ![]u8 {
    if (width % 2 != 0 or rows % 2 != 0 or fine.len != 4 + node_bytes * width * rows) return error.InvalidNodes;
    const cw = width / 2;
    const cr = rows / 2;
    const out = try a.alloc(u8, 4 + node_bytes * cw * cr);
    errdefer a.free(out);
    std.mem.writeInt(u32, out[0..4], @intCast(cw * cr), .little);
    const walkable = try a.alloc(bool, cw * cr);
    defer a.free(walkable);
    for (0..cr) |cz| for (0..cw) |cx| {
        var all = true;
        for (0..2) |dz| for (0..2) |dx| {
            all = all and (try word(u32, fine, 4 + node_bytes * ((2 * cz + dz) * width + 2 * cx + dx) + 4)) & 1 != 0;
        };
        walkable[cz * cw + cx] = all;
    };
    for (0..cr) |cz| for (0..cw) |cx| {
        var penalty: u32 = 0;
        var position = [3]i64{ 0, 0, 0 };
        var erosion = true;
        var edge = false;
        var crossing: u8 = 0;
        for (0..2) |dz| for (0..2) |dx| {
            const at = 4 + node_bytes * ((2 * cz + dz) * width + 2 * cx + dx);
            penalty = @max(penalty, try word(u32, fine, at));
            for (0..3) |k| position[k] += try word(i32, fine, at + 8 + 4 * k);
            const grid = try word(u16, fine, at + 20);
            erosion = erosion and grid & 0x100 != 0;
            edge = edge or grid & 0x400 != 0;
            for (0..8) |d| {
                if (grid & (@as(u16, 1) << @intCast(d)) == 0) continue;
                const nx = @as(isize, @intCast(dx)) + neighbour_x[d];
                const nz = @as(isize, @intCast(dz)) + neighbour_z[d];
                if (nx >= 0 and nx < 2 and nz >= 0 and nz < 2) continue;
                const out_x = @divFloor(nx, 2);
                const out_z = @divFloor(nz, 2);
                for (0..8) |c| if (neighbour_x[c] == out_x and neighbour_z[c] == out_z) {
                    crossing |= @as(u8, 1) << @intCast(c);
                };
            }
        };
        const first = 4 + node_bytes * (2 * cz * width + 2 * cx);
        const here = walkable[cz * cw + cx];
        var connections: u16 = 0;
        if (here) for (0..8) |c| {
            if (crossing & (@as(u8, 1) << @intCast(c)) == 0) continue;
            const tx = @as(isize, @intCast(cx)) + neighbour_x[c];
            const tz = @as(isize, @intCast(cz)) + neighbour_z[c];
            if (tx < 0 or tz < 0 or tx >= cw or tz >= cr) continue;
            if (walkable[@as(usize, @intCast(tz)) * cw + @as(usize, @intCast(tx))]) connections |= @as(u16, 1) << @intCast(c);
        };
        const grid = (try word(u16, fine, first + 20) & ~@as(u16, 0x5ff)) | connections |
            (if (erosion) @as(u16, 0x100) else 0) | (if (edge) @as(u16, 0x400) else 0);
        const flags = (try word(u32, fine, first + 4) & ~@as(u32, 1)) | @intFromBool(here);
        const target = out[4 + node_bytes * (cz * cw + cx) ..][0..node_bytes];
        std.mem.writeInt(u32, target[0..4], penalty, .little);
        std.mem.writeInt(u32, target[4..8], flags, .little);
        for (0..3) |k| std.mem.writeInt(i32, target[8 + 4 * k ..][0..4], @intCast(@divFloor(position[k], 4)), .little);
        std.mem.writeInt(u16, target[20..22], grid, .little);
    };
    return out;
}
fn word(comptime T: type, data: []const u8, offset: usize) !T {
    if (offset > data.len or @sizeOf(T) > data.len - offset) return error.Truncated;
    return std.mem.readInt(T, data[offset..][0..@sizeOf(T)], .little);
}
// zlib's z_stream on Linux AArch64; the host library inflates the crop's ~10 MiB about 5x faster
// than std.compress.flate.
const ZStream = extern struct {
    next_in: ?[*]const u8 = null,
    avail_in: c_uint = 0,
    total_in: c_ulong = 0,
    next_out: ?[*]u8 = null,
    avail_out: c_uint = 0,
    total_out: c_ulong = 0,
    msg: ?[*:0]const u8 = null,
    state: ?*anyopaque = null,
    zalloc: ?*anyopaque = null,
    zfree: ?*anyopaque = null,
    @"opaque": ?*anyopaque = null,
    data_type: c_int = 0,
    adler: c_ulong = 0,
    reserved: c_ulong = 0,
};
const Zlib = struct {
    inflateInit2_: *const fn (*ZStream, c_int, [*:0]const u8, c_int) callconv(.c) c_int,
    inflate: *const fn (*ZStream, c_int) callconv(.c) c_int,
    inflateEnd: *const fn (*ZStream) callconv(.c) c_int,
    crc32: *const fn (c_ulong, [*]const u8, c_uint) callconv(.c) c_ulong,
};
var zlib: ?Zlib = null;
var zlib_once = std.once(loadZlib);
fn loadZlib() void {
    if (@import("builtin").os.tag != .linux or @import("builtin").cpu.arch != .aarch64) return;
    var library = std.DynLib.open("libz.so.1") catch return;
    var result: Zlib = undefined;
    inline for (.{ "inflateInit2_", "inflate", "inflateEnd", "crc32" }) |name| {
        @field(result, name) = library.lookup(@TypeOf(@field(result, name)), name) orelse {
            library.close();
            return;
        };
    }
    zlib = result;
}
fn inflateHost(z: Zlib, entry: Entry, output: []u8) !void {
    var stream = ZStream{ .next_in = entry.data.ptr, .avail_in = @intCast(entry.data.len), .next_out = output.ptr, .avail_out = @intCast(output.len) };
    if (z.inflateInit2_(&stream, -15, "1.2.11", @sizeOf(ZStream)) != 0) return error.Inflate;
    defer _ = z.inflateEnd(&stream);
    if (z.inflate(&stream, 4) != 1 or stream.total_out != output.len) return error.BadCrc;
    if (z.crc32(0, output.ptr, @intCast(output.len)) != entry.crc) return error.BadCrc;
}
fn unpack(a: Allocator, entry: Entry) ![]u8 {
    if (entry.size > 16 * 1024 * 1024) return error.TooLarge;
    const output = try a.alloc(u8, entry.size);
    errdefer a.free(output);
    zlib_once.call();
    if (entry.method == .deflate and entry.size > 0) if (zlib) |z| {
        try inflateHost(z, entry, output);
        return output;
    };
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
fn graph(a: Allocator, bytes: []const u8, bottom: u32, top: u32, coarse_fine: bool) !Graph {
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
    var cut_top: usize = @intFromFloat(@as(f64, @floatFromInt(top)) / node);
    if (low >= depth or cut_top >= depth - low) return error.InvalidWindow;
    const coarse = coarse_fine and node == 0.5 and width % 2 == 0 and depth - low - cut_top >= 3;
    // An odd row count loses its top fine row so every coarse node covers a full 2x2 block.
    if (coarse and (depth - low - cut_top) % 2 != 0) cut_top += 1;
    const removed_top = @as(f64, @floatFromInt(cut_top)) * node;
    const center_y = try field(try field(root, "center"), "y");
    center_y.* = .{ .float = try number(center_y.*) + (@as(f64, @floatFromInt(bottom)) - removed_top) / 2 };
    height.* = .{ .float = try number(height.*) - @as(f64, @floatFromInt(bottom)) - removed_top };
    if (coarse) (try field(root, "nodeSize")).* = .{ .float = 1 };
    return .{ .width = width, .depth = depth, .low = low, .high = depth - cut_top, .coarse = coarse, .json = try std.json.stringifyAlloc(a, root.*, .{}) };
}
fn find(entries: []const Entry, name: []const u8) !Entry {
    for (entries) |entry| if (std.mem.eql(u8, entry.name, name)) return entry;
    return error.MissingEntry;
}
const Archive = struct {
    data: std.ArrayList(u8),
    central: std.ArrayList(u8),
    count: u16 = 0,
    // Stored, not deflated: the A* serializer reads the archive once, right after the crop.
    fn add(self: *Archive, name: []const u8, data: []const u8) !void {
        const method: std.zip.CompressionMethod = .store;
        const offset: u32 = @intCast(self.data.items.len);
        const crc = std.hash.Crc32.hash(data);
        var local = std.mem.zeroes(std.zip.LocalFileHeader);
        local.signature = std.zip.local_file_header_sig;
        local.version_needed_to_extract = 20;
        local.compression_method = method;
        local.crc32 = crc;
        local.compressed_size = @intCast(data.len);
        local.uncompressed_size = @intCast(data.len);
        local.filename_len = @intCast(name.len);
        try self.data.writer().writeStructEndian(local, .little);
        try self.data.appendSlice(name);
        try self.data.appendSlice(data);
        var central = std.mem.zeroes(std.zip.CentralDirectoryFileHeader);
        central.signature = std.zip.central_file_header_sig;
        central.version_made_by = 20;
        central.version_needed_to_extract = 20;
        central.compression_method = method;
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
fn nodeCount(g: Graph) usize {
    return if (g.coarse) (g.width / 2) * ((g.high - g.low) / 2) else g.width * (g.high - g.low);
}
pub fn crop(a: Allocator, source: []const u8, bottom: u32, top: u32, coarse_fine: bool) ![]u8 {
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
        g.* = try graph(a, bytes, bottom, top, coarse_fine);
        graph_count += 1;
        old_total += g.width * g.depth;
        new_total += nodeCount(g.*);
    }
    var archive = Archive{ .data = std.ArrayList(u8).init(a), .central = std.ArrayList(u8).init(a) };
    defer archive.data.deinit();
    defer archive.central.deinit();
    for (entries) |entry| {
        const bytes = try unpack(a, entry);
        defer a.free(bytes);
        var output: []const u8 = bytes;
        var owned: ?[]u8 = null;
        defer if (owned) |o| a.free(o);
        if (std.mem.eql(u8, entry.name, "node_link2.binary")) {
            if (bytes.len != 4 or try word(u32, bytes, 0) != 0) return error.UnsupportedLinks;
        } else if (std.mem.eql(u8, entry.name, "graph_references.binary")) {
            if (bytes.len != 4 * (old_total + 1) or try word(u32, bytes, 0) != old_total) return error.InvalidReferences;
            for (0..old_total) |i| if (try word(u32, bytes, 4 + i * 4) != i + 1) return error.InvalidReferences;
            std.mem.writeInt(u32, bytes[0..4], @intCast(new_total), .little);
            output = bytes[0 .. 4 * (new_total + 1)];
        } else if (std.mem.startsWith(u8, entry.name, "graph") and entry.name.len > 6 and entry.name[5] >= '0' and entry.name[5] <= '5') {
            const g = graphs[entry.name[5] - '0'];
            const rows = g.high - g.low;
            const n = nodeCount(g);
            const suffix = entry.name[6..];
            if (std.mem.eql(u8, suffix, ".json")) {
                output = g.json;
            } else if (std.mem.eql(u8, suffix, "_references.binary")) {
                if (bytes.len != 4 * g.width * g.depth) return error.InvalidReferences;
                for (bytes) |v| if (v != 255) return error.UnsupportedLinks;
                output = bytes[0 .. 4 * n];
            } else if (std.mem.eql(u8, suffix, "_extra.binary")) {
                if (bytes.len != 4 + 22 * g.width * g.depth or try word(u32, bytes, 0) != g.width * g.depth) return error.InvalidNodes;
                const selected = bytes[22 * g.low * g.width ..][0 .. 4 + 22 * g.width * rows];
                std.mem.writeInt(u32, selected[0..4], @intCast(g.width * rows), .little);
                for ([2]usize{ 0, rows - 1 }, 0..) |row, edge| {
                    if ((edge == 0 and bottom == 0) or (edge == 1 and g.high == g.depth)) continue;
                    const mask: u16 = if (edge == 0) 0x91 else 0x64;
                    for (0..g.width) |col| {
                        const at = 4 + 22 * (row * g.width + col) + 20;
                        const flags = try word(u16, selected, at);
                        std.mem.writeInt(u16, selected[at..][0..2], (flags & ~mask) | 0x400, .little);
                    }
                }
                output = selected;
                if (g.coarse) {
                    owned = try coarsen(a, selected, g.width, rows);
                    output = owned.?;
                }
            } else return error.UnsupportedEntry;
        } else if (!std.mem.eql(u8, entry.name, "meta.json")) return error.UnsupportedEntry;
        try archive.add(entry.name, output);
    }
    return archive.finish();
}
pub export fn dave_navigation_crop(source: [*]const u8, size: usize, bottom: u32, top: u32, coarse: bool, output: *?[*]u8, length: *usize) bool {
    output.* = null;
    length.* = 0;
    const result = crop(std.heap.page_allocator, source[0..size], bottom, top, coarse) catch |err| {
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

// One crop prepared on a worker for the region change in flight; the next open takes it only when
// its window matches, so a stale prediction falls back to the synchronous crop.
const Prepared = struct {
    thread: std.Thread,
    source: []u8,
    bottom: u32,
    top: u32,
    coarse: bool,
    result: ?[]u8 = null,
};
var prepared: ?*Prepared = null;
fn runPrepared(job: *Prepared) void {
    // Unity's main thread is CPU-bound in gameplay; the crop yields contended cores to it.
    _ = std.os.linux.syscall3(.setpriority, 0, 0, 5);
    job.result = crop(std.heap.page_allocator, job.source, job.bottom, job.top, job.coarse) catch null;
}
fn finishPrepared() ?*Prepared {
    const job = prepared orelse return null;
    prepared = null;
    job.thread.join();
    std.heap.page_allocator.free(job.source);
    return job;
}
pub export fn dave_navigation_crop_begin(source: [*]const u8, size: usize, bottom: u32, top: u32, coarse: bool) bool {
    dave_navigation_crop_discard();
    const a = std.heap.page_allocator;
    const job = a.create(Prepared) catch return false;
    job.* = .{ .thread = undefined, .source = a.dupe(u8, source[0..size]) catch {
        a.destroy(job);
        return false;
    }, .bottom = bottom, .top = top, .coarse = coarse };
    job.thread = std.Thread.spawn(.{}, runPrepared, .{job}) catch {
        a.free(job.source);
        a.destroy(job);
        return false;
    };
    job.thread.setName("DaveNavigation") catch {};
    prepared = job;
    return true;
}
pub export fn dave_navigation_crop_take(bottom: u32, top: u32, coarse: bool, output: *?[*]u8, length: *usize) bool {
    output.* = null;
    length.* = 0;
    const job = finishPrepared() orelse return false;
    defer std.heap.page_allocator.destroy(job);
    const result = job.result orelse return false;
    if (job.bottom != bottom or job.top != top or job.coarse != coarse) {
        std.heap.page_allocator.free(result);
        return false;
    }
    output.* = result.ptr;
    length.* = result.len;
    return true;
}
pub export fn dave_navigation_crop_discard() void {
    const job = finishPrepared() orelse return;
    if (job.result) |result| std.heap.page_allocator.free(result);
    std.heap.page_allocator.destroy(job);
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
        try archive.add(try std.fmt.bufPrint(&name_buf, "graph{d}.json", .{i}), json);
        var nodes: [4 + 40 * 22]u8 = undefined;
        std.mem.writeInt(u32, nodes[0..4], if (fault == .node_count) 39 else 40, .little);
        for (0..40) |n| {
            const at = 4 + n * 22;
            for (0..20) |k| nodes[at + k] = @truncate(n * 31 + k * 7 + i);
            std.mem.writeInt(u16, nodes[at..][20..22], 0x2ff, .little);
        }
        try archive.add(try std.fmt.bufPrint(&name_buf, "graph{d}_extra.binary", .{i}), &nodes);
        var refs = [_]u8{255} ** (40 * 4);
        if (fault == .cross_link) refs[0] = 0;
        try archive.add(try std.fmt.bufPrint(&name_buf, "graph{d}_references.binary", .{i}), &refs);
    }
    var refs: [4 * 241]u8 = undefined;
    std.mem.writeInt(u32, refs[0..4], 240, .little);
    for (0..240) |i| std.mem.writeInt(u32, refs[4 + 4 * i ..][0..4], @intCast(i + 1), .little);
    if (fault == .node_reference) std.mem.writeInt(u32, refs[4..8], 2, .little);
    try archive.add("graph_references.binary", &refs);
    try archive.add("node_link2.binary", &.{ 0, 0, 0, 0 });
    try archive.add(if (fault == .duplicate) "node_link2.binary" else "meta.json", "{\"version\":\"fixture\"}");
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
    const cropped = try crop(a, source, 5, 5, false);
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
    const uncut = try crop(a, source, 0, 0, false);
    defer a.free(uncut);
    const before = try fixtureEntry(a, source, "graph0_extra.binary");
    defer a.free(before);
    const after = try fixtureEntry(a, uncut, "graph0_extra.binary");
    defer a.free(after);
    try std.testing.expectEqualSlices(u8, before, after);
    const cropped = try crop(a, source, 5, 0, false);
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
        const result = crop(a, source, 5, 5, false);
        if (result) |bytes| {
            a.free(bytes);
            return error.InvalidFixtureAccepted;
        } else |_| {}
        try std.testing.expectEqualSlices(u8, original, source);
    }
    const source = try fixture(a, .none);
    defer a.free(source);
    try std.testing.expectError(error.InvalidWindow, crop(a, source, 1, 0, false));
    try std.testing.expectError(error.InvalidWindow, crop(a, source, 20, 0, false));
    if (crop(a, source[0 .. source.len - 22], 5, 5, false)) |bytes| {
        a.free(bytes);
        return error.TruncatedArchiveAccepted;
    } else |_| {}
}
fn fineGrid(a: Allocator, width: usize, rows: usize, blocked: ?[2]usize) ![]u8 {
    const out = try a.alloc(u8, 4 + node_bytes * width * rows);
    std.mem.writeInt(u32, out[0..4], @intCast(width * rows), .little);
    for (0..rows) |z| for (0..width) |x| {
        const at = 4 + node_bytes * (z * width + x);
        const open = blocked == null or blocked.?[0] != x or blocked.?[1] != z;
        var grid: u16 = 0x100;
        if (open) for (0..8) |d| {
            const nx = @as(isize, @intCast(x)) + neighbour_x[d];
            const nz = @as(isize, @intCast(z)) + neighbour_z[d];
            if (nx < 0 or nz < 0 or nx >= width or nz >= rows) continue;
            if (blocked) |b| if (b[0] == nx and b[1] == nz) continue;
            grid |= @as(u16, 1) << @intCast(d);
        };
        std.mem.writeInt(u32, out[at..][0..4], @intCast(z * width + x), .little);
        std.mem.writeInt(u32, out[at + 4 ..][0..4], 0x0100_0000 | @as(u32, @intFromBool(open)), .little);
        std.mem.writeInt(i32, out[at + 8 ..][0..4], @intCast(x * 500), .little);
        std.mem.writeInt(i32, out[at + 12 ..][0..4], -7000, .little);
        std.mem.writeInt(i32, out[at + 16 ..][0..4], @intCast(z * 500), .little);
        std.mem.writeInt(u16, out[at + 20 ..][0..2], grid, .little);
    };
    return out;
}
test "coarse nodes merge 2x2 blocks, keep blocked cells closed and connect across open edges" {
    const a = std.testing.allocator;
    const fine = try fineGrid(a, 4, 4, .{ 2, 2 });
    defer a.free(fine);
    const coarse = try coarsen(a, fine, 4, 4);
    defer a.free(coarse);
    try std.testing.expectEqual(@as(usize, 4 + 4 * node_bytes), coarse.len);
    try std.testing.expectEqual(@as(u32, 4), try word(u32, coarse, 0));
    const node = struct {
        fn at(i: usize) usize {
            return 4 + node_bytes * i;
        }
    }.at;
    try std.testing.expectEqual(@as(u32, 5), try word(u32, coarse, node(0)));
    try std.testing.expectEqual(@as(u32, 0x0100_0001), try word(u32, coarse, node(0) + 4));
    try std.testing.expectEqual(@as(i32, 250), try word(i32, coarse, node(0) + 8));
    try std.testing.expectEqual(@as(i32, -7000), try word(i32, coarse, node(0) + 12));
    try std.testing.expectEqual(@as(i32, 250), try word(i32, coarse, node(0) + 16));
    // (0,0) reaches +x and +z but not the blocked diagonal block; (1,1) contains the blocked cell.
    try std.testing.expectEqual(@as(u16, 0x100 | 0x02 | 0x04), try word(u16, coarse, node(0) + 20));
    try std.testing.expectEqual(@as(u32, 0x0100_0000), try word(u32, coarse, node(3) + 4));
    try std.testing.expectEqual(@as(u16, 0), try word(u16, coarse, node(3) + 20) & 0xff);
    try std.testing.expectEqual(@as(u16, 0x08 | 0x40), try word(u16, coarse, node(1) + 20) & 0xff);
    try std.testing.expectEqual(@as(u16, 0x01 | 0x10), try word(u16, coarse, node(2) + 20) & 0xff);
    const open = try fineGrid(a, 4, 4, null);
    defer a.free(open);
    const full = try coarsen(a, open, 4, 4);
    defer a.free(full);
    try std.testing.expectEqual(@as(u16, 0x100 | 0x02 | 0x04 | 0x20), try word(u16, full, node(0) + 20));
    try std.testing.expectEqual(@as(u16, 0x100 | 0x01 | 0x08 | 0x80), try word(u16, full, node(3) + 20));
    try std.testing.expectError(error.InvalidNodes, coarsen(a, open, 4, 3));
}
test "coarsening an archive halves fine grids, drops an odd top row and keeps other grids" {
    const a = std.testing.allocator;
    var archive = Archive{ .data = std.ArrayList(u8).init(a), .central = std.ArrayList(u8).init(a) };
    defer archive.data.deinit();
    defer archive.central.deinit();
    var total: usize = 0;
    for (0..6) |i| {
        var name_buf: [40]u8 = undefined;
        const fine = i < 4;
        const width: usize = if (fine) 4 else 2;
        const depth: usize = if (fine) 21 else 11;
        const json = try std.fmt.allocPrint(a,
            \\{{"nodeSize":{s},"useJumpPointSearch":false,"rotation":{{"x":-90,"y":270,"z":90}},"unclampedSize":{{"x":2,"y":{s}}},"center":{{"x":7,"y":-10,"z":3}}}}
        , .{ if (fine) "0.5" else "1", if (fine) "10.5" else "11" });
        defer a.free(json);
        try archive.add(try std.fmt.bufPrint(&name_buf, "graph{d}.json", .{i}), json);
        const nodes = try fineGrid(a, width, depth, null);
        defer a.free(nodes);
        try archive.add(try std.fmt.bufPrint(&name_buf, "graph{d}_extra.binary", .{i}), nodes);
        const refs = try a.alloc(u8, 4 * width * depth);
        defer a.free(refs);
        @memset(refs, 255);
        try archive.add(try std.fmt.bufPrint(&name_buf, "graph{d}_references.binary", .{i}), refs);
        total += width * depth;
    }
    const refs = try a.alloc(u8, 4 * (total + 1));
    defer a.free(refs);
    std.mem.writeInt(u32, refs[0..4], @intCast(total), .little);
    for (0..total) |i| std.mem.writeInt(u32, refs[4 + 4 * i ..][0..4], @intCast(i + 1), .little);
    try archive.add("graph_references.binary", refs);
    try archive.add("node_link2.binary", &.{ 0, 0, 0, 0 });
    try archive.add("meta.json", "{}");
    const source = try archive.finish();
    defer a.free(source);
    const result = crop(a, source, 0, 0, true);
    if (result) |bytes| {
        defer a.free(bytes);
        const nodes = try fixtureEntry(a, bytes, "graph0_extra.binary");
        defer a.free(nodes);
        try std.testing.expectEqual(@as(u32, 20), try word(u32, nodes, 0));
        const coarse_json = try fixtureEntry(a, bytes, "graph0.json");
        defer a.free(coarse_json);
        var parsed = try std.json.parseFromSlice(std.json.Value, a, coarse_json, .{});
        defer parsed.deinit();
        try std.testing.expectEqual(@as(f64, 1), try number((try field(&parsed.value, "nodeSize")).*));
        try std.testing.expectEqual(@as(f64, 10), try number((try field(try field(&parsed.value, "unclampedSize"), "y")).*));
        try std.testing.expectEqual(@as(f64, -10.25), try number((try field(try field(&parsed.value, "center"), "y")).*));
        const kept = try fixtureEntry(a, bytes, "graph5_extra.binary");
        defer a.free(kept);
        try std.testing.expectEqual(@as(u32, 22), try word(u32, kept, 0));
        const all = try fixtureEntry(a, bytes, "graph_references.binary");
        defer a.free(all);
        try std.testing.expectEqual(@as(u32, 4 * 20 + 2 * 22), try word(u32, all, 0));
    } else |err| return err;
}
test "deflated entries inflate and reject a wrong checksum" {
    const a = std.testing.allocator;
    var plain: [70000]u8 = undefined;
    for (&plain, 0..) |*byte, i| byte.* = @truncate(i *% 2654435761 >> 13 ^ i / 7);
    var packed_bytes = std.ArrayList(u8).init(a);
    defer packed_bytes.deinit();
    var input = std.io.fixedBufferStream(&plain);
    try std.compress.flate.compress(input.reader(), packed_bytes.writer(), .{});
    const entry = Entry{ .name = "graph0_extra.binary", .data = packed_bytes.items, .size = plain.len, .crc = std.hash.Crc32.hash(&plain), .method = .deflate };
    const output = try unpack(a, entry);
    defer a.free(output);
    try std.testing.expectEqualSlices(u8, &plain, output);
    if (@import("builtin").os.tag == .linux and @import("builtin").cpu.arch == .aarch64 and @import("builtin").link_libc)
        try std.testing.expect(zlib != null);
    var wrong = entry;
    wrong.crc ^= 1;
    try std.testing.expectError(error.BadCrc, unpack(a, wrong));
}

test "a prepared crop matches the synchronous crop and is taken only for its window" {
    const a = std.testing.allocator;
    const source = try fixture(a, .none);
    defer a.free(source);
    const expected = try crop(a, source, 5, 0, false);
    defer a.free(expected);
    var output: ?[*]u8 = null;
    var length: usize = 0;
    try std.testing.expect(!dave_navigation_crop_take(5, 0, false, &output, &length));
    try std.testing.expect(dave_navigation_crop_begin(source.ptr, source.len, 5, 0, false));
    try std.testing.expect(dave_navigation_crop_take(5, 0, false, &output, &length));
    try std.testing.expectEqualSlices(u8, expected, output.?[0..length]);
    dave_navigation_free(output.?, length);
    try std.testing.expect(!dave_navigation_crop_take(5, 0, false, &output, &length));
    try std.testing.expect(dave_navigation_crop_begin(source.ptr, source.len, 5, 0, false));
    try std.testing.expect(!dave_navigation_crop_take(0, 5, false, &output, &length));
    try std.testing.expect(output == null and length == 0);
    try std.testing.expect(dave_navigation_crop_begin(source.ptr, source.len, 5, 0, false));
    try std.testing.expect(dave_navigation_crop_begin(source.ptr, source.len, 0, 5, false));
    dave_navigation_crop_discard();
    try std.testing.expect(!dave_navigation_crop_take(0, 5, false, &output, &length));
}
