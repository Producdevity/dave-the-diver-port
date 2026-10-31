const std = @import("std");
const format = @import("texture_cache_format.zig");

const Enum = c_uint;
const Storage = *const fn (Enum, c_int, Enum, c_int, c_int) callconv(.c) void;
const SubImage = *const fn (Enum, c_int, c_int, c_int, c_int, c_int, Enum, c_int, ?[*]const u8) callconv(.c) void;
const Image = *const fn (Enum, c_int, Enum, c_int, c_int, c_int, c_int, ?[*]const u8) callconv(.c) void;
const Delete = *const fn (c_int, [*]const c_uint) callconv(.c) void;
const GetInteger = *const fn (Enum, *c_int) callconv(.c) void;
const Resolve = *const fn ([*:0]const u8) callconv(.c) ?*anyopaque;

const texture_2d: Enum = 0x0DE1;
const texture_binding_2d: Enum = 0x8069;
const unpack_buffer_binding: Enum = 0x88EF;

extern fn dave_android_asset_root() [*:0]const u8;

var real_storage: ?Storage = null;
var real_sub_image: ?SubImage = null;
var real_image: ?Image = null;
var real_delete: ?Delete = null;
var get_integer: ?GetInteger = null;

const Pending = struct { name: c_uint, format: Enum, width: c_int, height: c_int };
const Table = struct { entries: []const format.Entry, data: std.fs.File, divisor: c_int };
const Replacement = struct { bytes: []const u8, divisor: c_int };
const Cache = struct {
    half: Table,
    quarter: ?Table,
    buffer: []u8,
    pending: [32]Pending = undefined,
    pending_count: usize = 0,
    replaced: u64 = 0,
    saved: u64 = 0,
    missed: u64 = 0,

    fn replacement(self: *Cache, upload: []const u8, internal: Enum, width: c_int, height: c_int) ?Replacement {
        const block = format.glBlock(internal) orelse return null;
        const hash = std.hash.XxHash64.hash(0, upload);
        var table = self.half;
        var found = format.find(self.half.entries, hash);
        if (self.quarter) |quarter| if (format.find(quarter.entries, hash)) |entry| {
            table = quarter;
            found = entry;
        };
        const entry = found orelse {
            self.missed += 1;
            return null;
        };
        const expected = if (table.divisor == 4) format.quarterSize(entry.*) else format.halfSize(entry.*);
        if (entry.width != width or entry.height != height or entry.block != block.block or
            entry.srgb != @intFromBool(block.srgb) or entry.size != expected or entry.size > self.buffer.len)
            return null;
        const bytes = self.buffer[0..entry.size];
        var read: usize = 0;
        while (read < bytes.len) {
            const count = std.posix.pread(table.data.handle, bytes[read..], entry.offset + read) catch return null;
            if (count == 0) return null;
            read += count;
        }
        self.replaced += 1;
        self.saved += upload.len - bytes.len;
        if (self.replaced % 100 == 1)
            std.io.getStdErr().writer().print("Texture cache replaced={d} saved_kib={d} missed={d}\n", .{ self.replaced, self.saved >> 10, self.missed }) catch {};
        return .{ .bytes = bytes, .divisor = table.divisor };
    }

    fn take(self: *Cache, name: c_uint) ?Pending {
        for (self.pending[0..self.pending_count], 0..) |item, index| {
            if (item.name != name) continue;
            self.pending[index] = self.pending[self.pending_count - 1];
            self.pending_count -= 1;
            return item;
        }
        return null;
    }
};

var mutex: std.Thread.Mutex = .{};
var opened = false;
var cache: ?Cache = null;

fn loadTable(directory: std.fs.Dir, index_name: []const u8, data_name: []const u8, magic: *const [8]u8, divisor: c_int) ?Table {
    const index = directory.openFile(index_name, .{}) catch return null;
    defer index.close();
    var header: [16]u8 = undefined;
    if ((index.readAll(&header) catch return null) != header.len or !std.mem.eql(u8, header[0..8], magic)) return null;
    const count = std.mem.readInt(u32, header[8..12], .little);
    const entries = std.heap.page_allocator.alloc(format.Entry, count) catch return null;
    if ((index.readAll(std.mem.sliceAsBytes(entries)) catch 0) != entries.len * @sizeOf(format.Entry)) {
        std.heap.page_allocator.free(entries);
        return null;
    }
    for (entries, 0..) |entry, at| if (at > 0 and entries[at - 1].hash >= entry.hash) {
        std.heap.page_allocator.free(entries);
        return null;
    };
    const data = directory.openFile(data_name, .{}) catch {
        std.heap.page_allocator.free(entries);
        return null;
    };
    return .{ .entries = entries, .data = data, .divisor = divisor };
}

fn load() ?Cache {
    var path: [std.fs.max_path_bytes]u8 = undefined;
    const directory_path = std.fmt.bufPrint(&path, "{s}/../{s}", .{ std.mem.span(dave_android_asset_root()), format.directory }) catch return null;
    var directory = std.fs.cwd().openDir(directory_path, .{}) catch return null;
    defer directory.close();
    const half = loadTable(directory, format.index_name, format.data_name, format.magic, 2) orelse return null;
    const quarter = loadTable(directory, format.quarter_index_name, format.quarter_data_name, format.quarter_magic, 4);
    var largest: usize = 0;
    for (half.entries) |entry| largest = @max(largest, entry.size);
    if (quarter) |table| for (table.entries) |entry| {
        largest = @max(largest, entry.size);
    };
    const buffer = std.heap.page_allocator.alloc(u8, largest) catch {
        for ([_]?Table{ half, quarter }) |value| if (value) |table| {
            table.data.close();
            std.heap.page_allocator.free(table.entries);
        };
        return null;
    };
    std.io.getStdErr().writer().print("Texture cache entries={d} quarter={d}\n", .{ half.entries.len, if (quarter) |table| table.entries.len else 0 }) catch {};
    return .{ .half = half, .quarter = quarter, .buffer = buffer };
}

fn active() ?*Cache {
    if (!opened) {
        opened = true;
        cache = load();
    }
    return if (cache) |*value| value else null;
}

fn bound() c_uint {
    var value: c_int = 0;
    get_integer.?(texture_binding_2d, &value);
    return @bitCast(value);
}

fn clientMemory() bool {
    var value: c_int = 0;
    get_integer.?(unpack_buffer_binding, &value);
    return value == 0;
}

fn candidate(internal: Enum, width: c_int, height: c_int) bool {
    _ = format.glBlock(internal) orelse return false;
    return width >= 256 and height >= 256 and @rem(width, 2) == 0 and @rem(height, 2) == 0;
}

fn texStorage2D(target: Enum, levels: c_int, internal: Enum, width: c_int, height: c_int) callconv(.c) void {
    if (target == texture_2d and levels == 1 and real_sub_image != null and candidate(internal, width, height)) {
        mutex.lock();
        defer mutex.unlock();
        if (active()) |state| if (state.pending_count < state.pending.len) {
            // Storage is chosen once the upload identifies the texture.
            state.pending[state.pending_count] = .{ .name = bound(), .format = internal, .width = width, .height = height };
            state.pending_count += 1;
            return;
        };
    }
    real_storage.?(target, levels, internal, width, height);
}

fn compressedTexSubImage2D(target: Enum, level: c_int, x: c_int, y: c_int, width: c_int, height: c_int, internal: Enum, size: c_int, data: ?[*]const u8) callconv(.c) void {
    if (target == texture_2d) {
        mutex.lock();
        defer mutex.unlock();
        if (cache) |*state| if (state.pending_count > 0) if (state.take(bound())) |pending| {
            if (level == 0 and x == 0 and y == 0 and width == pending.width and height == pending.height and
                internal == pending.format and size > 0 and data != null and clientMemory())
            {
                if (state.replacement(data.?[0..@intCast(size)], internal, width, height)) |smaller| {
                    const w = @divExact(width, smaller.divisor);
                    const h = @divExact(height, smaller.divisor);
                    real_storage.?(target, 1, internal, w, h);
                    real_sub_image.?(target, 0, 0, 0, w, h, internal, @intCast(smaller.bytes.len), smaller.bytes.ptr);
                    return;
                }
            }
            real_storage.?(target, 1, pending.format, pending.width, pending.height);
        };
    }
    real_sub_image.?(target, level, x, y, width, height, internal, size, data);
}

fn compressedTexImage2D(target: Enum, level: c_int, internal: Enum, width: c_int, height: c_int, border: c_int, size: c_int, data: ?[*]const u8) callconv(.c) void {
    if (target == texture_2d and level == 0 and border == 0 and size > 0 and data != null and candidate(internal, width, height)) {
        mutex.lock();
        defer mutex.unlock();
        if (active()) |state| if (clientMemory()) if (state.replacement(data.?[0..@intCast(size)], internal, width, height)) |smaller| {
            real_image.?(target, 0, internal, @divExact(width, smaller.divisor), @divExact(height, smaller.divisor), 0, @intCast(smaller.bytes.len), smaller.bytes.ptr);
            return;
        };
    }
    real_image.?(target, level, internal, width, height, border, size, data);
}

fn deleteTextures(count: c_int, names: [*]const c_uint) callconv(.c) void {
    {
        mutex.lock();
        defer mutex.unlock();
        if (cache) |*state| if (state.pending_count > 0) for (names[0..@intCast(@max(count, 0))]) |name| {
            _ = state.take(name);
        };
    }
    real_delete.?(count, names);
}

/// Wraps the GL entry points Unity uses for texture storage; returns null for other names.
export fn dave_texture_cache_lookup(name: [*:0]const u8, real: ?*anyopaque, resolve: Resolve) ?*anyopaque {
    const address = real orelse return null;
    const symbol = std.mem.span(name);
    const wrapper: *const anyopaque = if (std.mem.eql(u8, symbol, "glTexStorage2D")) wrap: {
        real_storage = @ptrCast(@alignCast(address));
        break :wrap &texStorage2D;
    } else if (std.mem.eql(u8, symbol, "glCompressedTexSubImage2D")) wrap: {
        real_sub_image = @ptrCast(@alignCast(address));
        break :wrap &compressedTexSubImage2D;
    } else if (std.mem.eql(u8, symbol, "glCompressedTexImage2D")) wrap: {
        real_image = @ptrCast(@alignCast(address));
        break :wrap &compressedTexImage2D;
    } else if (std.mem.eql(u8, symbol, "glDeleteTextures")) wrap: {
        real_delete = @ptrCast(@alignCast(address));
        break :wrap &deleteTextures;
    } else return null;
    if (get_integer == null) get_integer = @ptrCast(@alignCast(resolve("glGetIntegerv") orelse return null));
    return @constCast(wrapper);
}
