const std = @import("std");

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
