const std = @import("std");

pub export fn dave_string_from_utf8(bytes: ?[*]const u8, length: usize, output: *?[*]const u16, count: *usize) ?*String {
    output.* = null;
    count.* = 0;
    const input = if (bytes) |data| data[0..length] else if (length == 0) &.{} else return null;
    const value = String.fromUtf8(std.heap.c_allocator, input) catch return null;
    output.* = value.units.ptr;
    count.* = value.units.len;
    return value;
}

pub export fn dave_string_destroy(value: *String) void {
    value.destroy(std.heap.c_allocator);
}

pub const String = struct {
    units: []u16,
    utf: [:0]u8,
    references: std.atomic.Value(usize) = std.atomic.Value(usize).init(0),

    pub fn create(allocator: std.mem.Allocator, units: []const u16) !*String {
        var size: usize = 0;
        for (units) |unit| size = try std.math.add(usize, size, width(unit));
        if (size > std.math.maxInt(i32)) return error.OutOfMemory;
        const result = try allocator.create(String);
        errdefer allocator.destroy(result);
        const owned = try allocator.dupe(u16, units);
        errdefer allocator.free(owned);
        const utf = try allocator.allocSentinel(u8, size, 0);
        _ = encode(units, utf.ptr);
        result.* = .{ .units = owned, .utf = utf };
        return result;
    }

    pub fn fromModified(allocator: std.mem.Allocator, bytes: []const u8) !*String {
        var units = std.ArrayList(u16).init(allocator);
        defer units.deinit();
        var index: usize = 0;
        while (index < bytes.len) {
            const first = bytes[index];
            const count: usize = if (first > 0 and first < 0x80) 1 else if (first & 0xe0 == 0xc0) 2 else if (first & 0xf0 == 0xe0) 3 else return error.InvalidModifiedUtf8;
            if (count > bytes.len - index) return error.InvalidModifiedUtf8;
            var unit: u16 = first & @as(u8, if (count == 1) 0x7f else if (count == 2) 0x1f else 0x0f);
            for (bytes[index + 1 ..][0 .. count - 1]) |next| {
                if (next & 0xc0 != 0x80) return error.InvalidModifiedUtf8;
                unit = (unit << 6) | (next & 0x3f);
            }
            if ((count == 2 and unit != 0 and unit < 0x80) or (count == 3 and unit < 0x800)) return error.InvalidModifiedUtf8;
            try units.append(unit);
            index += count;
        }
        return create(allocator, units.items);
    }

    // Ordinary UTF-8 replaces each maximal ill-formed prefix with U+FFFD.
    pub fn fromUtf8(allocator: std.mem.Allocator, bytes: []const u8) !*String {
        if (bytes.len > std.math.maxInt(i32)) return error.OutOfMemory;
        var units = std.ArrayList(u16).init(allocator);
        defer units.deinit();
        var index: usize = 0;
        while (index < bytes.len) {
            const first = bytes[index];
            index += 1;
            if (first < 0x80) {
                try units.append(first);
                continue;
            }
            const count: usize = switch (first) {
                0xc2...0xdf => 2,
                0xe0...0xef => 3,
                0xf0...0xf4 => 4,
                else => {
                    try units.append(0xfffd);
                    continue;
                },
            };
            var point: u21 = first & @as(u8, if (count == 2) 0x1f else if (count == 3) 0x0f else 0x07);
            var consumed: usize = 1;
            while (consumed < count and index < bytes.len) : (consumed += 1) {
                const next = bytes[index];
                const lower: u8 = if (consumed == 1 and first == 0xe0) 0xa0 else if (consumed == 1 and first == 0xf0) 0x90 else 0x80;
                const upper: u8 = if (consumed == 1 and first == 0xed) 0x9f else if (consumed == 1 and first == 0xf4) 0x8f else 0xbf;
                if (next < lower or next > upper) break;
                point = (point << 6) | (next & 0x3f);
                index += 1;
            }
            if (consumed != count) {
                try units.append(0xfffd);
            } else if (point < 0x10000) {
                try units.append(@intCast(point));
            } else {
                try units.append(@intCast(0xd800 + ((point - 0x10000) >> 10)));
                try units.append(@intCast(0xdc00 + ((point - 0x10000) & 0x3ff)));
            }
        }
        return create(allocator, units.items);
    }

    pub fn retain(self: *String) void {
        _ = self.references.fetchAdd(1, .monotonic);
    }

    pub fn release(self: *String, allocator: std.mem.Allocator) void {
        if (self.references.fetchSub(1, .acq_rel) == 1) self.destroy(allocator);
    }

    pub fn destroy(self: *String, allocator: std.mem.Allocator) void {
        allocator.free(self.units);
        allocator.free(self.utf);
        allocator.destroy(self);
    }
};

fn width(unit: u16) usize {
    return if (unit > 0 and unit < 0x80) 1 else if (unit < 0x800) 2 else 3;
}

// JNI encodes UTF-16 code units separately, including NUL and unpaired surrogates.
pub fn encode(units: []const u16, output: [*]u8) usize {
    var index: usize = 0;
    for (units) |unit| {
        switch (width(unit)) {
            1 => output[index] = @intCast(unit),
            2 => {
                output[index] = @as(u8, @intCast(unit >> 6)) | 0xc0;
                output[index + 1] = @as(u8, @intCast(unit & 0x3f)) | 0x80;
            },
            else => {
                output[index] = @as(u8, @intCast(unit >> 12)) | 0xe0;
                output[index + 1] = @as(u8, @intCast((unit >> 6) & 0x3f)) | 0x80;
                output[index + 2] = @as(u8, @intCast(unit & 0x3f)) | 0x80;
            },
        }
        index += width(unit);
    }
    return index;
}
