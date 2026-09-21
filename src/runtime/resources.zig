const std = @import("std");

// Android ResourceTypes.h: ResTable_package, ResTable_type and ResStringPool.
// This index resolves names only; resource values/configuration selection are separate.
pub const Table = struct {
    arena: std.heap.ArenaAllocator,
    names: std.StringHashMapUnmanaged(u32) = .{},
    ids: std.AutoHashMapUnmanaged(u32, []const u8) = .{},

    pub fn init(allocator: std.mem.Allocator, data: []const u8) !Table {
        var self = Table{ .arena = std.heap.ArenaAllocator.init(allocator) };
        errdefer self.deinit();
        const root = try Chunk.read(data, 0);
        if (root.kind != 2 or root.header < 12 or root.data.len != data.len) return error.InvalidResourceTable;
        var count: u32 = 0;
        var offset: usize = root.header;
        while (offset < data.len) {
            const child = try Chunk.read(data, offset);
            if (child.kind == 0x200) {
                try self.package(child);
                count += 1;
            }
            offset += child.data.len;
        }
        if (count != try number(u32, data, 8)) return error.InvalidResourceTable;
        return self;
    }

    pub fn deinit(self: *Table) void {
        self.arena.deinit();
        self.* = undefined;
    }

    pub fn identifier(self: *const Table, name: []const u8, default_type: []const u8, default_package: []const u8) u32 {
        const digits = if (name.len != 0 and (name[0] == '+' or name[0] == '-')) name[1..] else name;
        if (digits.len != 0 and std.mem.indexOfNone(u8, digits, "0123456789") == null) {
            if (std.fmt.parseInt(i32, name, 10)) |numeric| return @bitCast(numeric) else |_| {}
        }
        var package_name = default_package;
        var type_name = default_type;
        var entry_name = name;
        if (std.mem.indexOfScalar(u8, entry_name, ':')) |colon| {
            package_name = entry_name[0..colon];
            entry_name = entry_name[colon + 1 ..];
        }
        if (std.mem.indexOfScalar(u8, entry_name, '/')) |slash| {
            type_name = entry_name[0..slash];
            entry_name = entry_name[slash + 1 ..];
        }
        var buffer: [4096]u8 = undefined;
        const key = std.fmt.bufPrint(&buffer, "{s}:{s}/{s}", .{ package_name, type_name, entry_name }) catch return 0;
        return self.names.get(key) orelse 0;
    }

    fn package(self: *Table, chunk: Chunk) !void {
        if (chunk.header < 284) return error.InvalidResourceTable;
        const data = chunk.data;
        const id = try number(u32, data, 8);
        if (id == 0 or id > 255) return error.UnsupportedResourcePackage;
        const allocator = self.arena.allocator();
        var units: [128]u16 = undefined;
        var length: usize = 0;
        while (length < units.len) : (length += 1) {
            units[length] = try number(u16, data, 12 + length * 2);
            if (units[length] == 0) break;
        }
        if (length == 0 or length == units.len) return error.InvalidResourceTable;
        const package_name = try std.unicode.utf16LeToUtf8Alloc(allocator, units[0..length]);
        const type_offset = try number(u32, data, 268);
        const key_offset = try number(u32, data, 276);
        if (type_offset < chunk.header or key_offset < chunk.header) return error.UnsupportedInheritedResourcePool;
        const types = try stringPool(allocator, try Chunk.read(data, type_offset));
        const keys = try stringPool(allocator, try Chunk.read(data, key_offset));
        const type_id_offset = if (chunk.header >= 288) try number(u32, data, 284) else 0;
        if (type_id_offset > 254) return error.InvalidResourceTable;
        var offset: usize = chunk.header;
        while (offset < data.len) {
            const child = try Chunk.read(data, offset);
            if (child.kind == 0x201) try self.resourceType(child, id, package_name, type_id_offset, types, keys);
            offset += child.data.len;
        }
    }

    fn resourceType(self: *Table, chunk: Chunk, package_id: u32, package_name: []const u8, type_id_offset: u32, types: []const []const u8, keys: []const []const u8) !void {
        if (chunk.header < 24) return error.InvalidResourceTable;
        const data = chunk.data;
        const type_id: u32 = data[8];
        const flags = data[9];
        const count = try number(u32, data, 12);
        const start: usize = try number(u32, data, 16);
        const config_size = try number(u32, data, 20);
        if (type_id == 0 or type_id > types.len or type_id + type_id_offset > 255 or count > 65536 or
            flags > 2 or config_size < 4 or config_size > chunk.header - 20 or try number(u16, data, 10) != 0)
            return error.InvalidResourceTable;
        const index_size: usize = if (flags == 2) 2 else 4;
        if (start < chunk.header or count * index_size > start - chunk.header or start > data.len)
            return error.InvalidResourceTable;
        var previous: ?u32 = null;
        for (0..count) |i| {
            var entry_id: u32 = @intCast(i);
            var offset: u32 = undefined;
            if (flags == 1) {
                entry_id = try number(u16, data, chunk.header + i * 4);
                if (previous) |last| if (entry_id <= last) return error.InvalidResourceTable;
                previous = entry_id;
                offset = @as(u32, try number(u16, data, chunk.header + i * 4 + 2)) * 4;
            } else if (flags == 2) {
                const value = try number(u16, data, chunk.header + i * 2);
                if (value == 0xffff) continue;
                offset = @as(u32, value) * 4;
            } else {
                offset = try number(u32, data, chunk.header + i * 4);
                if (offset == 0xffffffff) continue;
            }
            const entry = try span(data, start + offset, 8);
            const entry_flags = try number(u16, entry, 2);
            const compact = entry_flags & 8 != 0;
            if (entry_flags & 1 != 0 and compact) return error.InvalidResourceTable;
            const key = if (compact) @as(u32, try number(u16, entry, 0)) else try number(u32, entry, 4);
            if (key >= keys.len) return error.InvalidResourceTable;
            if (!compact) {
                const size = try number(u16, entry, 0);
                if (size < 8) return error.InvalidResourceTable;
                _ = try span(data, start + offset, size);
                if (entry_flags & 1 != 0) {
                    if (size < 16) return error.InvalidResourceTable;
                    const maps = try number(u32, data, start + offset + 12);
                    _ = try span(data, start + offset + size, @as(usize, maps) * 12);
                } else {
                    const value = try span(data, start + offset + size, 8);
                    if (try number(u16, value, 0) != 8 or value[2] != 0) return error.InvalidResourceTable;
                }
            }
            const id = (package_id << 24) | ((type_id + type_id_offset) << 16) | entry_id;
            var buffer: [4096]u8 = undefined;
            const name = try std.fmt.bufPrint(&buffer, "{s}:{s}/{s}", .{ package_name, types[type_id - 1], keys[key] });
            if (self.ids.get(id)) |existing| {
                if (!std.mem.eql(u8, existing, name)) return error.ConflictingResourceName;
                continue;
            }
            if (self.names.contains(name)) return error.ConflictingResourceIdentifier;
            const allocator = self.arena.allocator();
            const owned = try allocator.dupe(u8, name);
            try self.names.put(allocator, owned, id);
            try self.ids.put(allocator, id, owned);
        }
    }
};

const Chunk = struct {
    kind: u16,
    header: usize,
    data: []const u8,

    fn read(data: []const u8, offset: usize) !Chunk {
        const header = try number(u16, data, offset + 2);
        const size = try number(u32, data, offset + 4);
        if (header < 8 or size < header or size % 4 != 0 or offset % 4 != 0) return error.InvalidResourceTable;
        return .{ .kind = try number(u16, data, offset), .header = header, .data = try span(data, offset, size) };
    }
};

fn span(data: []const u8, offset: usize, length: usize) ![]const u8 {
    if (offset > data.len or length > data.len - offset) return error.InvalidResourceTable;
    return data[offset..][0..length];
}

fn number(comptime T: type, data: []const u8, offset: usize) !T {
    return std.mem.readInt(T, (try span(data, offset, @sizeOf(T)))[0..@sizeOf(T)], .little);
}

fn poolLength(comptime T: type, data: []const u8, offset: *usize) !usize {
    const first = try number(T, data, offset.*);
    offset.* += @sizeOf(T);
    const high = @as(T, 1) << (@bitSizeOf(T) - 1);
    if (first & high == 0) return first;
    const second = try number(T, data, offset.*);
    offset.* += @sizeOf(T);
    return (@as(usize, first & ~high) << @bitSizeOf(T)) | second;
}

fn stringPool(allocator: std.mem.Allocator, chunk: Chunk) ![]const []const u8 {
    if (chunk.kind != 1 or chunk.header < 28) return error.InvalidResourceTable;
    const data = chunk.data;
    const count: usize = try number(u32, data, 8);
    const styles: usize = try number(u32, data, 12);
    const flags = try number(u32, data, 16);
    const start: usize = try number(u32, data, 20);
    const style_start: usize = try number(u32, data, 24);
    const end = if (style_start == 0) data.len else style_start;
    if (start < chunk.header or (count + styles) * 4 > start - chunk.header or start > end or end > data.len)
        return error.InvalidResourceTable;
    const strings = try allocator.alloc([]const u8, count);
    for (strings, 0..) |*text, i| {
        var offset = start + try number(u32, data, chunk.header + i * 4);
        if (flags & 0x100 != 0) {
            const units = try poolLength(u8, data[0..end], &offset);
            const length = try poolLength(u8, data[0..end], &offset);
            const encoded = try span(data[0..end], offset, length + 1);
            if (encoded[length] != 0 or (try std.unicode.calcUtf16LeLen(encoded[0..length])) != units) return error.InvalidResourceTable;
            text.* = try allocator.dupe(u8, encoded[0..length]);
        } else {
            const length = try poolLength(u16, data[0..end], &offset);
            const encoded = try span(data[0..end], offset, (length + 1) * 2);
            if (try number(u16, encoded, length * 2) != 0) return error.InvalidResourceTable;
            const units = try allocator.alloc(u16, length);
            defer allocator.free(units);
            for (units, 0..) |*unit, j| unit.* = std.mem.readInt(u16, encoded[j * 2 ..][0..2], .little);
            text.* = try std.unicode.utf16LeToUtf8Alloc(allocator, units);
        }
    }
    return strings;
}

fn fileSize(file: std.fs.File) std.posix.FStatError!u64 {
    return @intCast((try std.posix.fstat(file.handle)).size);
}

pub fn readApk(allocator: std.mem.Allocator, file: std.fs.File) !Table {
    const stream = std.io.SeekableStream(std.fs.File, std.fs.File.SeekError, std.fs.File.GetSeekPosError, std.fs.File.seekTo, std.fs.File.seekBy, std.fs.File.getPos, fileSize){ .context = file };
    var iterator = try std.zip.Iterator(@TypeOf(stream)).init(stream);
    var data: ?[]u8 = null;
    defer if (data) |bytes| allocator.free(bytes);
    const name = "resources.arsc";
    while (try iterator.next()) |entry| {
        if (entry.filename_len != name.len) continue;
        var filename: [name.len]u8 = undefined;
        try file.seekTo(entry.header_zip_offset + @sizeOf(std.zip.CentralDirectoryFileHeader));
        if (try file.readAll(&filename) != filename.len) return error.TruncatedArchive;
        if (!std.mem.eql(u8, &filename, name)) continue;
        if (data != null) return error.DuplicateResourceTable;
        if (entry.flags.encrypted) return error.EncryptedResourceTable;
        if (entry.uncompressed_size > 64 * 1024 * 1024) return error.ResourceTableTooLarge;
        try file.seekTo(entry.file_offset);
        const local = try file.reader().readStructEndian(std.zip.LocalFileHeader, .little);
        if (!std.mem.eql(u8, &local.signature, "PK\x03\x04") or local.filename_len != name.len or
            local.compression_method != entry.compression_method or @as(u16, @bitCast(local.flags)) != @as(u16, @bitCast(entry.flags)))
            return error.InvalidResourceArchive;
        if (try file.readAll(&filename) != filename.len or !std.mem.eql(u8, &filename, name)) return error.InvalidResourceArchive;
        if (local.crc32 != 0 and local.crc32 != entry.crc32) return error.InvalidResourceArchive;
        const position = try file.getPos();
        const size = try fileSize(file);
        if (position > size or local.extra_len > size - position or entry.compressed_size > size - position - local.extra_len)
            return error.TruncatedArchive;
        try file.seekBy(local.extra_len);
        data = try allocator.alloc(u8, @intCast(entry.uncompressed_size));
        var output = std.io.fixedBufferStream(data.?);
        var limited = std.io.limitedReader(file.reader(), entry.compressed_size);
        const crc = try std.zip.decompress(entry.compression_method, entry.uncompressed_size, limited.reader(), output.writer());
        if (limited.bytes_left != 0 or crc != entry.crc32) return error.InvalidResourceArchive;
    }
    return Table.init(allocator, data orelse return error.MissingResourceTable);
}
