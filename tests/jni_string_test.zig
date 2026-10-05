const std = @import("std");
const String = @import("jni_string").String;
const allocator = std.testing.allocator;

fn decoded(bytes: []const u8, expected: []const u16) !void {
    const value = try String.fromUtf8(allocator, bytes);
    defer value.destroy(allocator);
    try std.testing.expectEqualSlices(u16, expected, value.units);
    const roundtrip = try String.fromModified(allocator, value.utf);
    defer roundtrip.destroy(allocator);
    try std.testing.expectEqualSlices(u16, expected, roundtrip.units);
}

test "ordinary UTF-8 preserves NUL, scalar boundaries and supplementary characters" {
    try decoded("", &.{});
    try decoded("A\x00B", &.{ 'A', 0, 'B' });
    try decoded("\x7f\xc2\x80\xdf\xbf\xe0\xa0\x80\xed\x9f\xbf\xee\x80\x80\xef\xbf\xbf", &.{ 0x7f, 0x80, 0x7ff, 0x800, 0xd7ff, 0xe000, 0xffff });
    try decoded("\xf0\x90\x80\x80\xf0\x9f\x8c\x8a\xf4\x8f\xbf\xbf", &.{ 0xd800, 0xdc00, 0xd83c, 0xdf0a, 0xdbff, 0xdfff });
    const value = try String.fromUtf8(allocator, "\x00\xf0\x9f\x8c\x8a");
    defer value.destroy(allocator);
    try std.testing.expectEqualStrings("\xc0\x80\xed\xa0\xbc\xed\xbc\x8a", value.utf);
}

test "UTF-8 replaces maximal malformed prefixes without consuming valid following bytes" {
    const r = 0xfffd;
    try decoded("\xc0\x80\xc1\xbf", &.{ r, r, r, r });
    try decoded("\x80\xbf\xf5\xff", &.{ r, r, r, r });
    try decoded("\xe0\x80\x80\xed\xa0\x80", &.{ r, r, r, r, r, r });
    try decoded("\xf0\x80\x80\x80\xf4\x90\x80\x80", &.{ r, r, r, r, r, r, r, r });
    try decoded("\xe2\x82A\xf0\x90\x80Z", &.{ r, 'A', r, 'Z' });
    try decoded("\xe2A\xc2\xa2", &.{ r, 'A', 0xa2 });
    try decoded("\xf8\x80\x80\x80\x80", &.{ r, r, r, r, r });
    for ([_][]const u8{ "\xc2", "\xe2", "\xe2\x82", "\xf0", "\xf0\x90", "\xf0\x90\x80" }) |truncated|
        try decoded(truncated, &.{r});
}

test "UTF-8 decoder agrees with standard conversion across Unicode scalar values" {
    var point: u21 = 0;
    while (point < 0x110000) : (point += 997) {
        if (point >= 0xd800 and point <= 0xdfff) continue;
        var bytes: [4]u8 = undefined;
        const count = try std.unicode.utf8Encode(point, &bytes);
        const expected = try std.unicode.utf8ToUtf16LeAlloc(allocator, bytes[0..count]);
        defer allocator.free(expected);
        try decoded(bytes[0..count], expected);
    }
}

fn allocationLifecycle(a: std.mem.Allocator) !void {
    const value = try String.fromUtf8(a, "text\x00\xe2\x82\xac\xf0\x9f\x8c\x8a\xf0\x90");
    defer value.destroy(a);
}

test "UTF-8 decoding releases every partial allocation on failure" {
    try std.testing.checkAllAllocationFailures(allocator, allocationLifecycle, .{});
}

test "native string bridge resets rejected output and owns independent UTF-16 buffers" {
    const bridge = @import("jni_string");
    var units: ?[*]const u16 = undefined;
    var count: usize = 123;
    try std.testing.expect(bridge.dave_string_from_utf8(null, 1, &units, &count) == null);
    try std.testing.expect(units == null);
    try std.testing.expectEqual(@as(usize, 0), count);
    try std.testing.expect(bridge.dave_string_from_utf8("x", @as(usize, std.math.maxInt(i32)) + 1, &units, &count) == null);
    try std.testing.expect(units == null);
    try std.testing.expectEqual(@as(usize, 0), count);

    const empty = bridge.dave_string_from_utf8(null, 0, &units, &count).?;
    defer bridge.dave_string_destroy(empty);
    try std.testing.expectEqual(@as(usize, 0), count);

    var bytes = [_]u8{ 'A', 0, 0xf0, 0x9f, 0x8c, 0x8a };
    const value = bridge.dave_string_from_utf8(&bytes, bytes.len, &units, &count).?;
    defer bridge.dave_string_destroy(value);
    const owned = units.?[0..count];
    @memset(&bytes, 0xff);
    const expected = [_]u16{ 'A', 0, 0xd83c, 0xdf0a };
    try std.testing.expectEqualSlices(u16, &expected, owned);

    for (0..256) |_| {
        const other = bridge.dave_string_from_utf8("route\xe2\x82\xac", 8, &units, &count).?;
        try std.testing.expectEqualSlices(u16, &.{ 'r', 'o', 'u', 't', 'e', 0x20ac }, units.?[0..count]);
        bridge.dave_string_destroy(other);
        try std.testing.expectEqualSlices(u16, &expected, owned);
    }
}
