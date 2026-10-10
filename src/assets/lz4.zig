const std = @import("std");

pub fn bound(size: usize) !usize {
    return std.math.add(usize, size, try std.math.add(usize, size / 255, 16));
}

pub fn encode(input: []const u8, output: []u8) error{ InvalidLz4, NoSpaceLeft }![]const u8 {
    if (input.len > std.math.maxInt(u32)) return error.InvalidLz4;
    if (output.len < (bound(input.len) catch return error.InvalidLz4)) return error.NoSpaceLeft;
    var table = [_]u32{0} ** 4096;
    var writer = std.io.fixedBufferStream(output);
    var at: usize = 0;
    var anchor: usize = 0;
    while (input.len >= 12 and at <= input.len - 12) {
        const word = std.mem.readInt(u32, input[at..][0..4], .little);
        const slot = (word *% 2654435761) >> 20;
        const previous = table[slot];
        table[slot] = @intCast(at + 1);
        if (previous == 0 or at - (previous - 1) > 65535 or
            word != std.mem.readInt(u32, input[previous - 1 ..][0..4], .little))
        {
            at += 1;
            continue;
        }
        const from = previous - 1;
        var matched: usize = 4;
        while (at + matched < input.len - 5 and input[from + matched] == input[at + matched]) matched += 1;
        const literals = at - anchor;
        const match = matched - 4;
        const out = writer.writer();
        try out.writeByte(@intCast(@as(usize, @min(literals, 15)) * 16 | @min(match, 15)));
        if (literals >= 15) try writeLength(out, literals - 15);
        try out.writeAll(input[anchor..at]);
        try out.writeInt(u16, @intCast(at - from), .little);
        if (match >= 15) try writeLength(out, match - 15);
        at += matched;
        anchor = at;
        if (at <= input.len - 12) {
            const tail = std.mem.readInt(u32, input[at - 2 ..][0..4], .little);
            table[(tail *% 2654435761) >> 20] = @intCast(at - 1);
        }
    }
    const remaining = input.len - anchor;
    const out = writer.writer();
    try out.writeByte(@intCast(@as(usize, @min(remaining, 15)) * 16));
    if (remaining >= 15) try writeLength(out, remaining - 15);
    try out.writeAll(input[anchor..]);
    return writer.getWritten();
}

fn writeLength(writer: anytype, value: usize) error{NoSpaceLeft}!void {
    var remaining = value;
    while (remaining >= 255) : (remaining -= 255) try writer.writeByte(255);
    try writer.writeByte(@intCast(remaining));
}

pub fn decode(input: []const u8, output: []u8) error{InvalidLz4}!void {
    var source: usize = 0;
    var destination: usize = 0;
    while (source < input.len) {
        const token = input[source];
        source += 1;
        const literals = try length(input, &source, token >> 4, output.len - destination);
        if (literals > input.len - source) return error.InvalidLz4;
        @memcpy(output[destination..][0..literals], input[source..][0..literals]);
        source += literals;
        destination += literals;
        if (source == input.len) {
            if (destination != output.len) return error.InvalidLz4;
            return;
        }
        if (input.len - source < 2) return error.InvalidLz4;
        const offset = std.mem.readInt(u16, input[source..][0..2], .little);
        source += 2;
        if (offset == 0 or offset > destination or output.len - destination < 4)
            return error.InvalidLz4;
        const match = 4 + try length(input, &source, token & 15, output.len - destination - 4);
        // Matches may overlap their source, including one-byte repeating runs.
        for (0..match) |_| {
            output[destination] = output[destination - offset];
            destination += 1;
        }
    }
    return error.InvalidLz4;
}

fn length(input: []const u8, position: *usize, initial: u8, limit: usize) error{InvalidLz4}!usize {
    var result: usize = initial;
    if (result > limit) return error.InvalidLz4;
    if (initial == 15) while (true) {
        if (position.* == input.len) return error.InvalidLz4;
        const extra = input[position.*];
        position.* += 1;
        if (extra > limit - result) return error.InvalidLz4;
        result += extra;
        if (extra != 255) break;
    };
    return result;
}

test "literal, overlapping match and extended match sequences" {
    var output: [300]u8 = undefined;
    try decode("\x00", output[0..0]);
    try decode("\x50hello", output[0..5]);
    try std.testing.expectEqualStrings("hello", output[0..5]);
    try decode("\x1fA\x01\x00\xff\x14\x50hello", &output);
    for (output[0..295]) |byte| try std.testing.expectEqual('A', byte);
    try std.testing.expectEqualStrings("hello", output[295..]);
    var literals = [_]u8{'x'} ** 283;
    literals[0..3].* = .{ 0xf0, 255, 10 };
    try decode(&literals, output[0..280]);
    for (output[0..280]) |byte| try std.testing.expectEqual('x', byte);
}

test "rejects truncation, invalid references and size mismatches" {
    var output: [300]u8 = undefined;
    for ([_][]const u8{ "", "\xf0", "\xf0\xff", "\x50hell", "\x10A\x00", "\x10A\x00\x00", "\x10A\x02\x00", "\x1fA\x01\x00", "\x1fA\x01\x00\xff\xff\x00" }) |input|
        try std.testing.expectError(error.InvalidLz4, decode(input, &output));
    try std.testing.expectError(error.InvalidLz4, decode("\x50hello", output[0..4]));
    try std.testing.expectError(error.InvalidLz4, decode("\x50hello", output[0..6]));
}

test "encoding handles empty, short, random, repeated and distant matches" {
    const allocator = std.testing.allocator;
    const data = try allocator.alloc(u8, 131072);
    defer allocator.free(data);
    const encoded = try allocator.alloc(u8, try bound(data.len));
    defer allocator.free(encoded);
    const restored = try allocator.alloc(u8, data.len);
    defer allocator.free(restored);
    var random = std.Random.DefaultPrng.init(703);
    for ([_]usize{ 0, 1, 4, 5, 12, 13, 15, 16, 255, 270, 65535, 65536, 131072 }) |size| {
        for (0..3) |kind| {
            switch (kind) {
                0 => random.random().bytes(data[0..size]),
                1 => @memset(data[0..size], 'A'),
                else => for (data[0..size], 0..) |*byte, index| {
                    byte.* = @intCast(index % 251);
                },
            }
            const bytes = try encode(data[0..size], encoded);
            try decode(bytes, restored[0..size]);
            try std.testing.expectEqualSlices(u8, data[0..size], restored[0..size]);
            if (kind != 0 and size >= 65535) try std.testing.expect(bytes.len < size / 10);
        }
    }
    try std.testing.expectError(error.NoSpaceLeft, encode("hello", encoded[0..5]));
}
