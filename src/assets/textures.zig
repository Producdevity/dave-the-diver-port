const std = @import("std");
const Source = @import("bundle_source.zig").Source;
const recipe = @import("texture_recipe.zig");
const format = @import("../runtime/graphics/texture_cache_format.zig");

extern fn dave_texture_codec_begin(block: c_uint, srgb: bool) ?*anyopaque;
extern fn dave_texture_codec_decode(codec: *anyopaque, blocks: [*]const u8, size: usize, width: c_uint, height: c_uint, rgba: [*]u8) c_int;
extern fn dave_texture_codec_encode(codec: *anyopaque, rgba: [*]const u8, width: c_uint, height: c_uint, blocks: [*]u8, size: usize) c_int;
extern fn dave_texture_codec_finish(codec: *anyopaque) void;

const partial = format.directory ++ ".partial";
const queue_capacity = 4;

/// Controller glyph atlases (Xbox, PlayStation, Switch): 100-texel glyphs drawn at 9-23 px without mipmaps,
/// so they are stored at quarter resolution to keep bilinear minification near 1-2x.
pub const quarter_hashes = [_]u64{ 0xe9b46eb33933db6f, 0x96cbc14fc798c408, 0x95cffa6cd99e9443 };

fn indexPresent(directory: std.fs.Dir, name: []const u8, magic: *const [8]u8) bool {
    var cache = directory.openDir(format.directory, .{ .no_follow = true }) catch return false;
    defer cache.close();
    const index = cache.openFile(name, .{}) catch return false;
    defer index.close();
    var header: [16]u8 = undefined;
    const read = index.readAll(&header) catch return false;
    return read == header.len and std.mem.eql(u8, header[0..8], magic);
}

pub fn present(directory: std.fs.Dir) bool {
    return indexPresent(directory, format.index_name, format.magic) and
        indexPresent(directory, format.quarter_index_name, format.quarter_magic);
}

/// Writes half-resolution copies of the recipe's bilinear ASTC textures found unchanged under `source`,
/// then quarter-resolution copies of the controller glyph atlases.
pub fn prepare(allocator: std.mem.Allocator, source: std.fs.Dir, output: std.fs.Dir) !void {
    if (!indexPresent(output, format.index_name, format.magic)) try prepareHalf(allocator, source, output);
    if (!indexPresent(output, format.quarter_index_name, format.quarter_magic)) try prepareQuarter(allocator, source, output);
}

fn prepareQuarter(allocator: std.mem.Allocator, source: std.fs.Dir, output: std.fs.Dir) !void {
    var cache = try output.openDir(format.directory, .{ .no_follow = true });
    defer cache.close();
    const data_partial = format.quarter_data_name ++ ".partial";
    const index_partial = format.quarter_index_name ++ ".partial";
    const data = try cache.createFile(data_partial, .{ .truncate = true });
    defer data.close();
    var entries = std.ArrayList(format.Entry).init(allocator);
    defer entries.deinit();
    var offset: u64 = 0;
    for (recipe.bundles) |bundle| for (bundle.textures) |texture| {
        if (std.mem.indexOfScalar(u64, &quarter_hashes, texture.hash) == null) continue;
        const bytes = (try readTexture(allocator, source, bundle, texture)) orelse continue;
        defer allocator.free(bytes);
        const quarter = try transcodeQuarter(allocator, texture, bytes);
        defer allocator.free(quarter);
        try data.pwriteAll(quarter, offset);
        try entries.append(.{ .hash = texture.hash, .offset = offset, .size = @intCast(quarter.len), .width = texture.width, .height = texture.height, .block = texture.block, .srgb = @intFromBool(texture.srgb) });
        offset += quarter.len;
    };
    std.mem.sort(format.Entry, entries.items, {}, struct {
        fn lessThan(_: void, left: format.Entry, right: format.Entry) bool {
            return left.hash < right.hash;
        }
    }.lessThan);
    try data.sync();
    const index = try cache.createFile(index_partial, .{ .truncate = true });
    defer index.close();
    var header = [_]u8{0} ** 16;
    @memcpy(header[0..8], format.quarter_magic);
    std.mem.writeInt(u32, header[8..12], @intCast(entries.items.len), .little);
    try index.writeAll(&header);
    try index.writeAll(std.mem.sliceAsBytes(entries.items));
    try index.sync();
    try cache.rename(data_partial, format.quarter_data_name);
    try cache.rename(index_partial, format.quarter_index_name);
    try std.io.getStdOut().writer().print("Prepared {d} quarter-resolution glyph atlases\n", .{entries.items.len});
}

/// Reads a recipe texture's ASTC blocks; null when its bundle range is missing or changed.
fn readTexture(allocator: std.mem.Allocator, source: std.fs.Dir, bundle: recipe.Bundle, texture: recipe.Texture) !?[]u8 {
    const file = source.openFile(bundle.path, .{}) catch |err| switch (err) {
        error.FileNotFound => return null,
        else => return err,
    };
    defer file.close();
    var reader = try Source.openUnverified(allocator, file);
    defer reader.deinit();
    const node = for (reader.nodes) |node| {
        if (std.mem.eql(u8, node.name, bundle.node)) break node;
    } else return null;
    if (texture.offset > node.length or texture.size > node.length - texture.offset or
        format.imageSize(texture.width, texture.height, texture.block) != texture.size) return null;
    const bytes = try allocator.alloc(u8, texture.size);
    errdefer allocator.free(bytes);
    try reader.readAt(node.offset + texture.offset, bytes);
    if (std.hash.XxHash64.hash(0, bytes) != texture.hash) {
        allocator.free(bytes);
        return null;
    }
    return bytes;
}

fn transcodeQuarter(allocator: std.mem.Allocator, texture: recipe.Texture, blocks: []const u8) ![]u8 {
    const codec = dave_texture_codec_begin(texture.block, texture.srgb) orelse return error.TextureCodecFailed;
    defer dave_texture_codec_finish(codec);
    const width: u32 = texture.width;
    const height: u32 = texture.height;
    if (width % 4 != 0 or height % 4 != 0) return error.UnsupportedTextureSize;
    const full = try allocator.alloc(u8, @as(usize, width) * height * 4);
    defer allocator.free(full);
    if (dave_texture_codec_decode(codec, blocks.ptr, blocks.len, width, height, full.ptr) != 0) return error.TextureDecodeFailed;
    const half = try allocator.alloc(u8, @as(usize, width / 2) * (height / 2) * 4);
    defer allocator.free(half);
    downscale(full, width, height, texture.srgb, half);
    const quarter = try allocator.alloc(u8, @as(usize, width / 4) * (height / 4) * 4);
    defer allocator.free(quarter);
    downscale(half, width / 2, height / 2, texture.srgb, quarter);
    const encoded = try allocator.alloc(u8, @intCast(format.imageSize(width / 4, height / 4, texture.block)));
    errdefer allocator.free(encoded);
    if (dave_texture_codec_encode(codec, quarter.ptr, width / 4, height / 4, encoded.ptr, encoded.len) != 0) return error.TextureEncodeFailed;
    return encoded;
}

fn prepareHalf(allocator: std.mem.Allocator, source: std.fs.Dir, output: std.fs.Dir) !void {
    output.deleteTree(partial) catch {};
    try output.makeDir(partial);
    errdefer output.deleteTree(partial) catch {};
    var cache = try output.openDir(partial, .{});
    defer cache.close();
    const data = try cache.createFile(format.data_name, .{ .exclusive = true });
    defer data.close();
    var shared = Shared{ .allocator = allocator, .data = data, .entries = std.ArrayList(format.Entry).init(allocator) };
    defer shared.entries.deinit();
    const started = std.time.milliTimestamp();
    var threads: [8]std.Thread = undefined;
    const count = @min(threads.len, @max(1, std.Thread.getCpuCount() catch 1));
    var spawned: usize = 0;
    defer {
        shared.close();
        for (threads[0..spawned]) |thread| thread.join();
    }
    while (spawned < count) : (spawned += 1) threads[spawned] = try std.Thread.spawn(.{}, worker, .{&shared});
    var skipped: usize = 0;
    var queued: usize = 0;
    for (recipe.bundles) |bundle| {
        const file = source.openFile(bundle.path, .{}) catch |err| switch (err) {
            error.FileNotFound => {
                skipped += bundle.textures.len;
                continue;
            },
            else => return err,
        };
        defer file.close();
        var reader = try Source.openUnverified(allocator, file);
        defer reader.deinit();
        const node = for (reader.nodes) |node| {
            if (std.mem.eql(u8, node.name, bundle.node)) break node;
        } else {
            skipped += bundle.textures.len;
            continue;
        };
        for (bundle.textures) |texture| {
            if (texture.offset > node.length or texture.size > node.length - texture.offset or
                format.imageSize(texture.width, texture.height, texture.block) != texture.size)
            {
                skipped += 1;
                continue;
            }
            const bytes = try allocator.alloc(u8, texture.size);
            var owned = true;
            defer if (owned) allocator.free(bytes);
            try reader.readAt(node.offset + texture.offset, bytes);
            if (std.hash.XxHash64.hash(0, bytes) != texture.hash) {
                skipped += 1;
                continue;
            }
            try shared.push(.{ .texture = texture, .data = bytes });
            owned = false;
            queued += 1;
            if (queued % 200 == 0)
                try std.io.getStdOut().writer().print("Prepared {d}/{d} textures\n", .{ shared.finished(), total() });
        }
    }
    shared.close();
    for (threads[0..spawned]) |thread| thread.join();
    spawned = 0;
    if (shared.failure) |err| return err;
    std.mem.sort(format.Entry, shared.entries.items, {}, struct {
        fn lessThan(_: void, left: format.Entry, right: format.Entry) bool {
            return left.hash < right.hash;
        }
    }.lessThan);
    try data.sync();
    const index = try cache.createFile(format.index_name, .{ .exclusive = true });
    defer index.close();
    var header = [_]u8{0} ** 16;
    @memcpy(header[0..8], format.magic);
    std.mem.writeInt(u32, header[8..12], @intCast(shared.entries.items.len), .little);
    try index.writeAll(&header);
    try index.writeAll(std.mem.sliceAsBytes(shared.entries.items));
    try index.sync();
    try output.rename(partial, format.directory);
    try std.io.getStdOut().writer().print("Prepared {d} half-resolution textures ({d} KiB) in {d} s; {d} unchanged textures not found\n", .{
        shared.entries.items.len, shared.offset >> 10, @divTrunc(std.time.milliTimestamp() - started, 1000), skipped,
    });
}

fn total() usize {
    var count: usize = 0;
    for (recipe.bundles) |bundle| count += bundle.textures.len;
    return count;
}

const Job = struct { texture: recipe.Texture, data: []u8 };

const Shared = struct {
    allocator: std.mem.Allocator,
    data: std.fs.File,
    entries: std.ArrayList(format.Entry),
    mutex: std.Thread.Mutex = .{},
    changed: std.Thread.Condition = .{},
    jobs: [queue_capacity]Job = undefined,
    head: usize = 0,
    count: usize = 0,
    closed: bool = false,
    offset: u64 = 0,
    failure: ?anyerror = null,

    fn push(self: *Shared, job: Job) !void {
        self.mutex.lock();
        defer self.mutex.unlock();
        while (self.count == queue_capacity and self.failure == null) self.changed.wait(&self.mutex);
        if (self.failure) |err| return err;
        self.jobs[(self.head + self.count) % queue_capacity] = job;
        self.count += 1;
        self.changed.broadcast();
    }

    fn pop(self: *Shared) ?Job {
        self.mutex.lock();
        defer self.mutex.unlock();
        while (self.count == 0 and !self.closed) self.changed.wait(&self.mutex);
        if (self.count == 0) return null;
        const job = self.jobs[self.head];
        self.head = (self.head + 1) % queue_capacity;
        self.count -= 1;
        self.changed.broadcast();
        return job;
    }

    fn close(self: *Shared) void {
        self.mutex.lock();
        defer self.mutex.unlock();
        self.closed = true;
        self.changed.broadcast();
    }

    fn finished(self: *Shared) usize {
        self.mutex.lock();
        defer self.mutex.unlock();
        return self.entries.items.len;
    }

    fn store(self: *Shared, texture: recipe.Texture, bytes: []const u8) !void {
        self.mutex.lock();
        defer self.mutex.unlock();
        try self.data.pwriteAll(bytes, self.offset);
        try self.entries.append(.{
            .hash = texture.hash,
            .offset = self.offset,
            .size = @intCast(bytes.len),
            .width = texture.width,
            .height = texture.height,
            .block = texture.block,
            .srgb = @intFromBool(texture.srgb),
        });
        self.offset += bytes.len;
    }

    fn fail(self: *Shared, err: anyerror) void {
        self.mutex.lock();
        defer self.mutex.unlock();
        if (self.failure == null) self.failure = err;
        self.changed.broadcast();
    }
};

fn worker(shared: *Shared) void {
    var codecs = [_]?*anyopaque{null} ** 6;
    defer for (codecs) |codec| if (codec) |handle| dave_texture_codec_finish(handle);
    while (shared.pop()) |job| {
        defer shared.allocator.free(job.data);
        transcode(shared, &codecs, job) catch |err| shared.fail(err);
    }
}

fn transcode(shared: *Shared, codecs: *[6]?*anyopaque, job: Job) !void {
    const texture = job.texture;
    const slot = @as(usize, switch (texture.block) {
        4 => 0,
        6 => 1,
        8 => 2,
        else => return error.UnsupportedTextureBlock,
    }) * 2 + @intFromBool(texture.srgb);
    if (codecs[slot] == null) codecs[slot] = dave_texture_codec_begin(texture.block, texture.srgb) orelse return error.TextureCodecFailed;
    const codec = codecs[slot].?;
    const width: u32 = texture.width;
    const height: u32 = texture.height;
    const full = try shared.allocator.alloc(u8, @as(usize, width) * height * 4);
    defer shared.allocator.free(full);
    if (dave_texture_codec_decode(codec, job.data.ptr, job.data.len, width, height, full.ptr) != 0) return error.TextureDecodeFailed;
    const half = try shared.allocator.alloc(u8, @as(usize, width / 2) * (height / 2) * 4);
    defer shared.allocator.free(half);
    downscale(full, width, height, texture.srgb, half);
    const encoded = try shared.allocator.alloc(u8, @intCast(format.imageSize(width / 2, height / 2, texture.block)));
    defer shared.allocator.free(encoded);
    if (dave_texture_codec_encode(codec, half.ptr, width / 2, height / 2, encoded.ptr, encoded.len) != 0) return error.TextureEncodeFailed;
    try shared.store(texture, encoded);
}

const Tables = struct {
    linear: [256]f32,
    srgb: [4097]u8,
};
var tables: Tables = undefined;
var tables_once = std.once(buildTables);

fn buildTables() void {
    for (&tables.linear, 0..) |*value, index| {
        const c = @as(f32, @floatFromInt(index)) / 255.0;
        value.* = if (c <= 0.04045) c / 12.92 else std.math.pow(f32, (c + 0.055) / 1.055, 2.4);
    }
    for (&tables.srgb, 0..) |*value, index| {
        const l = @as(f32, @floatFromInt(index)) / 4096.0;
        const c = if (l <= 0.0031308) l * 12.92 else 1.055 * std.math.pow(f32, l, 1.0 / 2.4) - 0.055;
        value.* = @intFromFloat(@round(std.math.clamp(c, 0, 1) * 255.0));
    }
}

/// 2x2 box filter; colour is weighted by alpha so transparent texels do not darken sprite edges.
pub fn downscale(input: []const u8, width: u32, height: u32, srgb: bool, output: []u8) void {
    tables_once.call();
    const half_width = width / 2;
    for (0..height / 2) |y| {
        for (0..half_width) |x| {
            var weighted = [_]f32{0} ** 3;
            var plain = [_]f32{0} ** 3;
            var weight: f32 = 0;
            var alpha: u32 = 0;
            for ([_]usize{ 0, 1 }) |dy| for ([_]usize{ 0, 1 }) |dx| {
                const pixel = input[((2 * y + dy) * width + 2 * x + dx) * 4 ..][0..4];
                const a = @as(f32, @floatFromInt(pixel[3])) / 255.0;
                alpha += pixel[3];
                weight += a;
                for (0..3) |channel| {
                    const value = if (srgb) tables.linear[pixel[channel]] else @as(f32, @floatFromInt(pixel[channel])) / 255.0;
                    weighted[channel] += value * a;
                    plain[channel] += value;
                }
            };
            const out = output[(y * half_width + x) * 4 ..][0..4];
            for (0..3) |channel| {
                const value = std.math.clamp(if (weight > 0) weighted[channel] / weight else plain[channel] / 4, 0, 1);
                out[channel] = if (srgb) tables.srgb[@intFromFloat(@round(value * 4096.0))] else @intFromFloat(@round(value * 255.0));
            }
            out[3] = @intCast((alpha + 2) / 4);
        }
    }
}

test "downscale weights colour by alpha and averages in linear light" {
    const input = [_]u8{
        255, 0, 0, 255, 0, 0, 0, 0,
        255, 0, 0, 255, 0, 0, 0, 0,
    };
    var output: [4]u8 = undefined;
    downscale(&input, 2, 2, false, &output);
    try std.testing.expectEqualSlices(u8, &.{ 255, 0, 0, 128 }, &output);
    const grey = [_]u8{
        0,   0,   0,   255, 255, 255, 255, 255,
        255, 255, 255, 255, 0,   0,   0,   255,
    };
    downscale(&grey, 2, 2, true, &output);
    try std.testing.expectEqualSlices(u8, &.{ 188, 188, 188, 255 }, &output);
    const clear = [_]u8{ 10, 20, 30, 0 } ** 4;
    downscale(&clear, 2, 2, false, &output);
    try std.testing.expectEqualSlices(u8, &.{ 10, 20, 30, 0 }, &output);
}

test "transcoded texture halves dimensions and stays close to the reference" {
    const width = 96;
    const height = 48;
    var source: [width * height * 4]u8 = undefined;
    for (0..height) |y| for (0..width) |x| {
        const pixel = source[(y * width + x) * 4 ..][0..4];
        pixel.* = .{ @intCast(x * 255 / width), @intCast(y * 255 / height), @intCast((x + y) % 256), 255 };
    };
    const codec = dave_texture_codec_begin(6, true) orelse return error.TextureCodecFailed;
    defer dave_texture_codec_finish(codec);
    var blocks: [format.imageSize(width, height, 6)]u8 = undefined;
    try std.testing.expectEqual(@as(c_int, 0), dave_texture_codec_encode(codec, &source, width, height, &blocks, blocks.len));
    var decoded: [width * height * 4]u8 = undefined;
    try std.testing.expectEqual(@as(c_int, 0), dave_texture_codec_decode(codec, &blocks, blocks.len, width, height, &decoded));
    var half: [width / 2 * height / 2 * 4]u8 = undefined;
    downscale(&decoded, width, height, true, &half);
    var encoded: [format.imageSize(width / 2, height / 2, 6)]u8 = undefined;
    try std.testing.expectEqual(@as(c_int, 0), dave_texture_codec_encode(codec, &half, width / 2, height / 2, &encoded, encoded.len));
    var check: [width / 2 * height / 2 * 4]u8 = undefined;
    try std.testing.expectEqual(@as(c_int, 0), dave_texture_codec_decode(codec, &encoded, encoded.len, width / 2, height / 2, &check));
    var squared: f64 = 0;
    for (half, check) |expected, actual| {
        const difference = @as(f64, @floatFromInt(expected)) - @as(f64, @floatFromInt(actual));
        squared += difference * difference;
    }
    const psnr = 10 * std.math.log10(255.0 * 255.0 / (squared / half.len));
    try std.testing.expect(psnr > 30);
}

test "quarter glyph atlases are recipe textures divisible by four" {
    var found: usize = 0;
    for (recipe.bundles) |bundle| for (bundle.textures) |texture| {
        if (std.mem.indexOfScalar(u64, &quarter_hashes, texture.hash) == null) continue;
        try std.testing.expect(texture.width % 4 == 0 and texture.height % 4 == 0);
        found += 1;
    };
    try std.testing.expectEqual(quarter_hashes.len, found);
}

test "recipe entries are internally consistent" {
    var hashes = std.AutoHashMap(u64, void).init(std.testing.allocator);
    defer hashes.deinit();
    for (recipe.bundles) |bundle| for (bundle.textures) |texture| {
        try std.testing.expectEqual(format.imageSize(texture.width, texture.height, texture.block), texture.size);
        try std.testing.expect(texture.width % 2 == 0 and texture.height % 2 == 0);
        try std.testing.expect(!(try hashes.getOrPut(texture.hash)).found_existing);
    };
}
