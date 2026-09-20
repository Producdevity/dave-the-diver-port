const std = @import("std");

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
