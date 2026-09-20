const std = @import("std");
const locale = @import("locale");
const c = @cImport({
    @cInclude("errno.h");
    @cInclude("locale.h");
});
const equal = std.testing.expectEqual;
fn function(comptime T: type, name: []const u8) T {
    return @ptrFromInt(locale.lookup(name) orelse @panic("missing locale import"));
}
const Create = *const fn (c_int, [*:0]const u8, locale.Locale) callconv(.c) locale.Locale;
const Use = *const fn (locale.Locale) callconv(.c) locale.Locale;
const Free = *const fn (locale.Locale) callconv(.c) void;
fn create() !locale.Locale {
    const result = function(Create, "newlocale")(0x1fbf, "C", null);
    if (result == null) return error.CreateLocaleFailed;
    return result;
}

test "locale lifecycle preserves per-thread selection" {
    const first = try create();
    defer function(Free, "freelocale")(first);
    const use = function(Use, "uselocale");
    const previous = use(first);
    if (previous == null) return error.SelectLocaleFailed;
    defer _ = use(previous);
    const Worker = struct {
        fn run(okay: *bool) void {
            const select = function(Use, "uselocale");
            const global: locale.Locale = @ptrFromInt(std.math.maxInt(usize));
            const before = select(global);
            defer _ = select(before);
            okay.* = before != null and select(null) == global;
        }
    };
    var okay = false;
    const worker = try std.Thread.spawn(.{}, Worker.run, .{&okay});
    worker.join();
    try std.testing.expect(okay);
    try equal(first, use(null));
    try equal(null, function(Create, "newlocale")(-1, "C", null));
    try equal(c.EINVAL, std.c._errno().*);
}

test "C locale classification and numeric parsing preserve ABI" {
    const handle = try create();
    defer function(Free, "freelocale")(handle);
    const Classify = *const fn (u32, locale.Locale) callconv(.c) c_int;
    try std.testing.expect(function(Classify, "iswlower_l")('a', handle) != 0);
    try equal(0, function(Classify, "iswlower_l")('A', handle));
    try equal(@as(u32, 'A'), function(*const fn (u32, locale.Locale) callconv(.c) u32, "towupper_l")('a', handle));
    const Parse = *const fn ([*:0]const u8, *?[*:0]u8, c_int, locale.Locale) callconv(.c) i64;
    var end: ?[*:0]u8 = null;
    try equal(-9223372036854775807, function(Parse, "strtoll_l")("-9223372036854775807x", &end, 10, handle));
    try std.testing.expectEqualStrings("x", std.mem.span(end.?));
    std.c._errno().* = 0;
    try equal(std.math.maxInt(i64), function(Parse, "strtoll_l")("9223372036854775808", &end, 10, handle));
    try equal(c.ERANGE, std.c._errno().*);
}

test "locale conventions and C collation use checked layouts" {
    const handle = try create();
    defer function(Free, "freelocale")(handle);
    const use = function(Use, "uselocale");
    const previous = use(handle);
    defer _ = use(previous);
    const conventions = function(*const fn () callconv(.c) *locale.Conventions, "localeconv")();
    try std.testing.expectEqualStrings(".", std.mem.span(conventions.decimal_point));
    try std.testing.expectEqualStrings("", std.mem.span(conventions.thousands_sep));
    try equal(std.math.maxInt(@TypeOf(conventions.frac_digits)), conventions.frac_digits);
    try equal(std.math.maxInt(@TypeOf(conventions.int_n_sign_posn)), conventions.int_n_sign_posn);
    const compare = function(*const fn ([*:0]const u8, [*:0]const u8, locale.Locale) callconv(.c) c_int, "strcoll_l");
    try std.testing.expect(compare("abc", "abd", handle) < 0);
    var transformed: [16]u8 = undefined;
    const transform = function(*const fn ([*]u8, [*:0]const u8, usize, locale.Locale) callconv(.c) usize, "strxfrm_l");
    try equal(3, transform(&transformed, "abc", transformed.len, handle));
    try std.testing.expectEqualStrings("abc", transformed[0..3]);
    try equal(null, locale.lookup("mbrtowc"));
}

test "Android defaults and locale aliases report one or four bytes" {
    try equal(4, locale.bionic___ctype_get_mb_cur_max());
    try std.testing.expectEqualStrings("C.UTF-8", std.mem.span(locale.bionic_setlocale(6, null).?));
    inline for (.{ "C", "POSIX", "C.UTF-8", "en_US.UTF-8", "" }, .{ 1, 1, 4, 4, 4 }) |name, width| {
        const handle = locale.bionic_newlocale(0, name, null) orelse return error.CreateLocaleFailed;
        defer function(Free, "freelocale")(handle);
        const previous = locale.bionic_uselocale(handle);
        defer _ = locale.bionic_uselocale(previous);
        try equal(width, locale.bionic___ctype_get_mb_cur_max());
    }
    try equal(null, locale.bionic_newlocale(0, null, null));
    try equal(c.EINVAL, std.c._errno().*);
    try equal(null, locale.bionic_newlocale(0, "not-a-locale", null));
    try equal(c.ENOENT, std.c._errno().*);
}

test "category changes select the global Android mode without replacing explicit locales" {
    const original = locale.bionic_setlocale(6, null).?;
    defer _ = locale.bionic_setlocale(6, original);
    const handle = locale.bionic_newlocale(1, "C.UTF-8", null) orelse return error.CreateLocaleFailed;
    defer function(Free, "freelocale")(handle);
    const previous = locale.bionic_uselocale(handle);
    defer _ = locale.bionic_uselocale(previous);
    try std.testing.expectEqualStrings("C", std.mem.span(locale.bionic_setlocale(1, "C").?));
    try equal(4, locale.bionic___ctype_get_mb_cur_max());
    _ = locale.bionic_uselocale(@ptrFromInt(std.math.maxInt(usize)));
    try equal(1, locale.bionic___ctype_get_mb_cur_max());
    try std.testing.expectEqualStrings("C", std.mem.span(locale.bionic_setlocale(0, null).?));
    try equal(null, locale.bionic_setlocale(13, "C.UTF-8"));
    try equal(c.EINVAL, std.c._errno().*);
    try equal(null, locale.bionic_setlocale(0, "not-a-locale"));
    try equal(c.ENOENT, std.c._errno().*);
    try equal(1, locale.bionic___ctype_get_mb_cur_max());
}

test "new threads begin in global mode even when the parent selects C" {
    const handle = try create();
    defer function(Free, "freelocale")(handle);
    const previous = locale.bionic_uselocale(handle);
    defer _ = locale.bionic_uselocale(previous);
    try equal(1, locale.bionic___ctype_get_mb_cur_max());
    const Worker = struct {
        fn run(width: *usize) void {
            width.* = locale.bionic___ctype_get_mb_cur_max();
        }
    };
    var width: usize = 0;
    const worker = try std.Thread.spawn(.{}, Worker.run, .{&width});
    worker.join();
    try equal(4, width);
    try equal(1, locale.bionic___ctype_get_mb_cur_max());
}

test "owned locale handles preserve base lifetime and leave firmware locale unchanged" {
    const host_before = try std.testing.allocator.dupe(u8, std.mem.span(c.setlocale(c.LC_ALL, null)));
    defer std.testing.allocator.free(host_before);
    const base = locale.bionic_newlocale(0, "C", null) orelse return error.CreateLocaleFailed;
    defer locale.bionic_freelocale(base);
    const derived = locale.bionic_newlocale(2, "en_US.UTF-8", base) orelse return error.CreateLocaleFailed;
    try std.testing.expect(base != derived);
    const previous = locale.bionic_uselocale(derived);
    try equal(4, locale.bionic___ctype_get_mb_cur_max());
    _ = locale.bionic_uselocale(base);
    locale.bionic_freelocale(derived);
    try equal(1, locale.bionic___ctype_get_mb_cur_max());
    _ = locale.bionic_uselocale(previous);
    try std.testing.expectEqualStrings(host_before, std.mem.span(c.setlocale(c.LC_ALL, null)));
}
