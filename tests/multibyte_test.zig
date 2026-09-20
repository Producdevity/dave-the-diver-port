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
