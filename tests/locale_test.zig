const std = @import("std");
const locale = @import("locale");
const c = @cImport({
    @cInclude("errno.h");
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
