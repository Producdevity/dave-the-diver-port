const std = @import("std");
const mb = @import("multibyte");
const c = @cImport({
    @cInclude("errno.h");
});
const equal = std.testing.expectEqual;

test "every split of UTF-8 input preserves byte-aligned state and reserved bytes" {
    inline for (.{ "A", "é", "日", "🐟" }, .{ 65, 0xe9, 0x65e5, 0x1f41f }) |text, expected| {
        for (1..text.len + 1) |split| {
            var guarded: [10]u8 align(8) = @splat(0xa5);
            const state: *mb.State = @ptrCast(&guarded[1]);
            state.sequence = @splat(0);
            var scalar: u32 = 0xdead;
            const first = mb.bionic_mbrtowc(&scalar, text, split, state);
            if (split < text.len) {
                try equal(mb.incomplete, first);
                try equal(0xdead, scalar);
                try equal(text.len - split, mb.bionic_mbrtowc(&scalar, text[split..].ptr, text.len - split, state));
            } else try equal(text.len, first);
            try equal(expected, scalar);
            try equal(1, mb.bionic_mbsinit(state));
            try equal(0xa5, guarded[0]);
            for (guarded[5..]) |byte| try equal(0xa5, byte);
        }
    }
}

test "malformed input resets conversion state without changing output" {
    var state: mb.State = .{};
    var scalar: u32 = 0xdead;
    for ([_][]const u8{ "\xc0\x80", "\xed\xa0\x80", "\xf4\x90\x80\x80", "\xf8\x88\x80\x80\x80", "\xe2A" }) |bytes| {
        try equal(mb.illegal, mb.bionic_mbrtowc(&scalar, bytes.ptr, bytes.len, &state));
        try equal(c.EILSEQ, std.c._errno().*);
        try equal(1, mb.bionic_mbsinit(&state));
        try equal(0xdead, scalar);
    }
    try equal(mb.incomplete, mb.bionic_mbrtowc(&scalar, "", 0, &state));
    try equal(mb.incomplete, mb.bionic_mbrtowc(&scalar, "\xe2", 1, &state));
    try equal(mb.illegal, mb.bionic_mbrtowc(&scalar, null, 0, &state));
    try equal(0, mb.bionic_mbrtowc(&scalar, "", 1, &state));
    try equal(0, scalar);
}

test "encoding is bounded to four bytes and preserves Android edge cases" {
    var state: mb.State = .{};
    var bytes: [8]u8 = @splat(0xa5);
    try equal(4, mb.bionic_wcrtomb(&bytes, 0x1f41f, &state));
    try std.testing.expectEqualStrings("🐟", bytes[0..4]);
    try equal(3, mb.bionic_wcrtomb(&bytes, 0xd800, &state));
    try std.testing.expectEqualSlices(u8, &.{ 0xed, 0xa0, 0x80 }, bytes[0..3]);
    try equal(4, mb.bionic_wcrtomb(&bytes, 0x1fffff, &state));
    const before = bytes;
    try equal(mb.illegal, mb.bionic_wcrtomb(&bytes, 0x200000, &state));
    try std.testing.expectEqualSlices(u8, &before, &bytes);
    for (bytes[4..]) |byte| try equal(0xa5, byte);
    state.sequence[0] = 0xe2;
    try equal(mb.illegal, mb.bionic_wcrtomb(&bytes, 'A', &state));
    try equal(1, mb.bionic_wcrtomb(null, 0xffffffff, &state));
    try equal(1, mb.bionic_mbsinit(&state));
}

test "legacy conversion reports incomplete input and retains its conversion state" {
    try equal(0, mb.bionic_mbtowc(null, null, 0));
    var scalar: u32 = 0xdead;
    try equal(-1, mb.bionic_mbtowc(&scalar, "\xc3", 1));
    try equal(c.EILSEQ, std.c._errno().*);
    try equal(1, mb.bionic_mbtowc(&scalar, "\xa9", 1));
    try equal(0xe9, scalar);
    try equal(0, mb.bionic_mbtowc(null, null, 0));
}

test "bulk decoding counts scalars and advances only converted input" {
    const text = "Aé日🐟";
    var source: ?[*]const u8 = text;
    var state: mb.State = .{};
    try equal(4, mb.bionic_mbsrtowcs(null, &source, 0, &state));
    try equal(@intFromPtr(text), @intFromPtr(source.?));
    var output: [6]u32 = @splat(0xdead);
    try equal(2, mb.bionic_mbsrtowcs(&output, &source, 2, &state));
    try std.testing.expectEqualSlices(u32, &.{ 'A', 0xe9 }, output[0..2]);
    try equal(@intFromPtr(text) + 3, @intFromPtr(source.?));
    try equal(2, mb.bionic_mbsrtowcs(&output, &source, output.len, &state));
    try std.testing.expectEqualSlices(u32, &.{ 0x65e5, 0x1f41f, 0, 0xdead }, output[0..4]);
    try equal(null, source);
}

test "bulk decode errors preserve prefix and identify bad or truncated input" {
    var source: ?[*]const u8 = "A\xe6\x97";
    const start = source.?;
    var output: [4]u32 = @splat(0xdead);
    var state: mb.State = .{};
    try equal(mb.illegal, mb.bionic_mbsnrtowcs(&output, &source, 3, output.len, &state));
    try equal(c.EILSEQ, std.c._errno().*);
    try equal(@intFromPtr(start) + 3, @intFromPtr(source.?));
    try equal('A', output[0]);
    try equal(0xdead, output[1]);
    try equal(1, mb.bionic_mbsinit(&state));
    source = "A\xff";
    const bad = source.?;
    try equal(mb.illegal, mb.bionic_mbsrtowcs(&output, &source, output.len, &state));
    try equal(@intFromPtr(bad) + 1, @intFromPtr(source.?));
}

test "bulk encoding never splits a character at the byte capacity" {
    const scalars = [_]u32{ 'A', 0xe9, 0x65e5, 0x1f41f, 0 };
    var source: ?[*]const u32 = &scalars;
    var state: mb.State = .{};
    try equal(10, mb.bionic_wcsrtombs(null, &source, 0, &state));
    try equal(@intFromPtr(&scalars), @intFromPtr(source.?));
    var output: [16]u8 = @splat(0xa5);
    try equal(1, mb.bionic_wcsrtombs(&output, &source, 2, &state));
    try equal('A', output[0]);
    try equal(0xa5, output[1]);
    try equal(@intFromPtr(&scalars[1]), @intFromPtr(source.?));
    try equal(9, mb.bionic_wcsrtombs(&output, &source, output.len, &state));
    try std.testing.expectEqualStrings("é日🐟\x00", output[0..10]);
    try equal(null, source);
    for (output[10..]) |byte| try equal(0xa5, byte);
}
