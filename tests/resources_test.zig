const std = @import("std");
const resources = @import("resources");
const testing = std.testing;

const Fixture = struct {
    bytes: [2048]u8 = @splat(0),
    used: usize = 0,
    type_offset: usize = 0,
    entry_offset: usize = 0,
    index_offset: usize = 0,

    fn put(self: *Fixture, comptime T: type, offset: usize, value: T) void {
        std.mem.writeInt(T, self.bytes[offset..][0..@sizeOf(T)], value, .little);
    }
    fn chunk(self: *Fixture, offset: usize, kind: u16, header: u16, size: usize) void {
        self.put(u16, offset, kind);
        self.put(u16, offset + 2, header);
        self.put(u32, offset + 4, @intCast(size));
    }
    fn pool(self: *Fixture, values: []const []const u8, utf8: bool) void {
        const start = self.used;
        const strings = 28 + values.len * 4;
        self.used += strings;
        self.put(u32, start + 8, @intCast(values.len));
        self.put(u32, start + 16, if (utf8) 0x100 else 0);
        self.put(u32, start + 20, @intCast(strings));
        for (values, 0..) |value, i| {
            self.put(u32, start + 28 + i * 4, @intCast(self.used - start - strings));
            if (utf8) {
                self.bytes[self.used] = @intCast(value.len);
                self.bytes[self.used + 1] = @intCast(value.len);
                @memcpy(self.bytes[self.used + 2 ..][0..value.len], value);
                self.used += value.len + 3;
            } else {
                self.put(u16, self.used, @intCast(value.len));
                for (value, 0..) |letter, j| self.put(u16, self.used + 2 + j * 2, letter);
                self.used += (value.len + 2) * 2;
            }
        }
        self.used = std.mem.alignForward(usize, self.used, 4);
        self.chunk(start, 1, 28, self.used - start);
    }
    fn make(flags: u8, compact: bool, utf8: bool) Fixture {
        var self = Fixture{};
        self.used = 300;
        self.put(u32, 8, 1);
        self.put(u32, 20, 0x73);
        for ("org.portmaster.fixture", 0..) |letter, i| self.put(u16, 24 + i * 2, letter);
        self.put(u32, 280, 288);
        self.pool(&.{"id"}, utf8);
        self.put(u32, 288, @intCast(self.used - 12));
        self.put(u32, 296, 3);
        self.pool(&.{ "surface", "alternate" }, utf8);
        self.type_offset = self.used;
        self.index_offset = self.used + 24;
        const indexes: usize = if (flags == 1) 4 else if (flags == 2) 8 else 12;
        self.entry_offset = self.index_offset + indexes;
        self.bytes[self.type_offset + 8] = 1;
        self.bytes[self.type_offset + 9] = flags;
        self.put(u32, self.type_offset + 12, if (flags == 1) 1 else 3);
        self.put(u32, self.type_offset + 16, @intCast(self.entry_offset - self.type_offset));
        self.put(u32, self.type_offset + 20, 4);
        if (flags == 1) {
            self.put(u16, self.index_offset, 2);
        } else if (flags == 2) {
            self.put(u16, self.index_offset, 0xffff);
            self.put(u16, self.index_offset + 2, 0xffff);
        } else {
            self.put(u32, self.index_offset, 0xffffffff);
            self.put(u32, self.index_offset + 4, 0xffffffff);
        }
        if (compact) {
            self.put(u16, self.entry_offset + 2, 0x1008);
            self.put(u32, self.entry_offset + 4, 123);
            self.used = self.entry_offset + 8;
        } else {
            self.put(u16, self.entry_offset, 8);
            self.put(u16, self.entry_offset + 8, 8);
            self.bytes[self.entry_offset + 11] = 0x10;
            self.put(u32, self.entry_offset + 12, 123);
            self.used = self.entry_offset + 16;
        }
        self.chunk(self.type_offset, 0x201, 24, self.used - self.type_offset);
        self.chunk(12, 0x200, 288, self.used - 12);
        self.chunk(0, 2, 12, self.used);
        return self;
    }
    fn data(self: *const Fixture) []const u8 {
        return self.bytes[0..self.used];
    }
};

test "resource names across dense, sparse, offset16, compact and UTF16 tables" {
    for ([_]u8{ 0, 1, 2 }) |flags| {
        for ([_]bool{ false, true }) |compact| {
            for ([_]bool{ false, true }) |utf8| {
                const fixture = Fixture.make(flags, compact, utf8);
                var table = try resources.Table.init(testing.allocator, fixture.data());
                defer table.deinit();
                try testing.expectEqual(@as(u32, 0x73040002), table.identifier("surface", "id", "org.portmaster.fixture"));
                try testing.expectEqual(@as(u32, 0x73040002), table.identifier("org.portmaster.fixture:id/surface", "wrong", "wrong"));
                try testing.expectEqual(@as(u32, 0x73040002), table.identifier("id/surface", "wrong", "org.portmaster.fixture"));
                try testing.expectEqual(@as(u32, 0), table.identifier("missing", "id", "org.portmaster.fixture"));
                try testing.expectEqual(@as(u32, 0), table.identifier("surface", "string", "org.portmaster.fixture"));
                try testing.expectEqual(@as(u32, 123), table.identifier("123", "", ""));
                try testing.expectEqual(@as(u32, 0), table.identifier("1_23", "", ""));
            }
        }
    }
}

test "truncated resource tables fail without leaking" {
    const fixture = Fixture.make(0, false, true);
    for (0..fixture.used) |length| {
        if (resources.Table.init(testing.allocator, fixture.bytes[0..length])) |result| {
            var table = result;
            table.deinit();
            return error.AcceptedTruncatedResourceTable;
        } else |_| {}
    }
}

test "invalid resource indexes and chunk bounds fail" {
    const original = Fixture.make(0, false, true);
    for ([_]struct { offset: usize, value: u32 }{
        .{ .offset = 8, .value = 2 },
        .{ .offset = 280, .value = 0xfffffffc },
        .{ .offset = original.type_offset + 16, .value = 0xfffffff0 },
        .{ .offset = original.index_offset + 8, .value = 0xfffffff0 },
        .{ .offset = original.entry_offset + 4, .value = 999 },
    }) |change| {
        var fixture = original;
        fixture.put(u32, change.offset, change.value);
        try testing.expectError(error.InvalidResourceTable, resources.Table.init(testing.allocator, fixture.data()));
    }
}

test "configuration variants keep resource identity and reject conflicting names" {
    var fixture = Fixture.make(0, false, true);
    const length = fixture.used - fixture.type_offset;
    @memcpy(fixture.bytes[fixture.used..][0..length], fixture.bytes[fixture.type_offset..fixture.used]);
    fixture.used += length;
    fixture.put(u32, 4, @intCast(fixture.used));
    fixture.put(u32, 16, @intCast(fixture.used - 12));
    var table = try resources.Table.init(testing.allocator, fixture.data());
    defer table.deinit();
    try testing.expectEqual(@as(usize, 1), table.names.count());
    fixture.put(u32, fixture.entry_offset + length + 4, 1);
    try testing.expectError(error.ConflictingResourceName, resources.Table.init(testing.allocator, fixture.data()));
}

test "complex resource entries retain names and validate map bounds" {
    var fixture = Fixture.make(0, false, true);
    fixture.put(u16, fixture.entry_offset, 16);
    fixture.put(u16, fixture.entry_offset + 2, 1);
    fixture.put(u32, fixture.entry_offset + 8, 0);
    fixture.put(u32, fixture.entry_offset + 12, 0);
    var table = try resources.Table.init(testing.allocator, fixture.data());
    defer table.deinit();
    try testing.expectEqual(@as(u32, 0x73040002), table.identifier("surface", "id", "org.portmaster.fixture"));
    fixture.put(u32, fixture.entry_offset + 12, 1);
    try testing.expectError(error.InvalidResourceTable, resources.Table.init(testing.allocator, fixture.data()));
}

fn archive(payload: []const u8, compressed: bool, copies: usize) ![]u8 {
    var compressed_data = std.ArrayList(u8).init(testing.allocator);
    defer compressed_data.deinit();
    if (compressed) {
        var input = std.io.fixedBufferStream(payload);
        try std.compress.flate.compress(input.reader(), compressed_data.writer(), .{});
    } else try compressed_data.appendSlice(payload);
    var output = std.ArrayList(u8).init(testing.allocator);
    errdefer output.deinit();
    const name = "resources.arsc";
    var local = std.mem.zeroes(std.zip.LocalFileHeader);
    local.signature = "PK\x03\x04".*;
    local.version_needed_to_extract = 20;
    local.compression_method = if (compressed) .deflate else .store;
    local.crc32 = std.hash.Crc32.hash(payload);
    local.compressed_size = @intCast(compressed_data.items.len);
    local.uncompressed_size = @intCast(payload.len);
    local.filename_len = name.len;
    for (0..copies) |_| {
        try output.writer().writeStructEndian(local, .little);
        try output.appendSlice(name);
        try output.appendSlice(compressed_data.items);
    }
    const directory_start = output.items.len;
    var central = std.mem.zeroes(std.zip.CentralDirectoryFileHeader);
    central.signature = "PK\x01\x02".*;
    central.version_needed_to_extract = 20;
    central.compression_method = local.compression_method;
    central.crc32 = local.crc32;
    central.compressed_size = local.compressed_size;
    central.uncompressed_size = local.uncompressed_size;
    central.filename_len = name.len;
    for (0..copies) |i| {
        central.local_file_header_offset = @intCast(i * (@sizeOf(std.zip.LocalFileHeader) + name.len + compressed_data.items.len));
        try output.writer().writeStructEndian(central, .little);
        try output.appendSlice(name);
    }
    var end = std.mem.zeroes(std.zip.EndRecord);
    end.signature = "PK\x05\x06".*;
    end.record_count_disk = @intCast(copies);
    end.record_count_total = @intCast(copies);
    end.central_directory_offset = @intCast(directory_start);
    end.central_directory_size = @intCast(output.items.len - directory_start);
    try output.writer().writeStructEndian(end, .little);
    return output.toOwnedSlice();
}

test "APK resource lookup reads stored and deflated entries with original IDs" {
    var tmp = testing.tmpDir(.{});
    defer tmp.cleanup();
    const fixture = Fixture.make(0, false, true);
    for ([_]bool{ false, true }) |compressed| {
        const bytes = try archive(fixture.data(), compressed, 1);
        defer testing.allocator.free(bytes);
        const file = try tmp.dir.createFile("fixture.apk", .{ .read = true });
        defer file.close();
        try file.writeAll(bytes);
        var table = try resources.readApk(testing.allocator, file);
        defer table.deinit();
        try testing.expectEqual(@as(u32, 0x73040002), table.identifier("surface", "id", "org.portmaster.fixture"));
    }
}

test "APK resource reader rejects duplicate tables, damaged CRC and inconsistent local names" {
    var tmp = testing.tmpDir(.{});
    defer tmp.cleanup();
    const fixture = Fixture.make(0, false, true);
    const duplicate = try archive(fixture.data(), false, 2);
    defer testing.allocator.free(duplicate);
    const file = try tmp.dir.createFile("fixture.apk", .{ .read = true });
    defer file.close();
    try file.writeAll(duplicate);
    try testing.expectError(error.DuplicateResourceTable, resources.readApk(testing.allocator, file));
    const bytes = try archive(fixture.data(), false, 1);
    defer testing.allocator.free(bytes);
    for ([_]usize{ 30, 30 + "resources.arsc".len + fixture.entry_offset + 12 }) |offset| {
        bytes[offset] ^= 1;
        try file.setEndPos(0);
        try file.seekTo(0);
        try file.writeAll(bytes);
        try testing.expectError(error.InvalidResourceArchive, resources.readApk(testing.allocator, file));
        bytes[offset] ^= 1;
    }
}
