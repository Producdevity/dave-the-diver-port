const std = @import("std");
const c = @cImport({
    @cUndef("_FORTIFY_SOURCE");
    @cDefine("_FORTIFY_SOURCE", "0");
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("locale.h");
    @cInclude("stdlib.h");
    @cInclude("string.h");
    @cInclude("wchar.h");
    @cInclude("wctype.h");
    @cInclude("time.h");
});

pub const Locale = ?*opaque {};
pub const Conventions = c.struct_lconv;
// Avoid glibc header inline aliases; bind the public exported symbols.
extern "c" fn btowc(c_int) u32;
extern "c" fn wctob(u32) c_int;

fn androidConventions() Conventions {
    var result = std.mem.zeroes(Conventions);
    inline for (std.meta.fields(Conventions)) |field| {
        if (@typeInfo(field.type) == .pointer) {
            @field(result, field.name) = @constCast(if (std.mem.eql(u8, field.name, "decimal_point")) "." else "");
        } else @field(result, field.name) = 255;
    }
    return result;
}

// Bionic exposes C monetary conventions for every supported locale. Android's
// unsigned-char sentinel is 255; firmware libc may instead use signed-char 127.
var conventions = androidConventions();
pub export fn bionic_localeconv() *Conventions {
    return &conventions;
}

comptime {
    if (@import("builtin").cpu.arch != .aarch64 or @import("builtin").os.tag != .linux)
        @compileError("Locale forwarding requires Linux AArch64");
    const categories = .{ "CTYPE", "NUMERIC", "TIME", "COLLATE", "MONETARY", "MESSAGES", "ALL", "PAPER", "NAME", "ADDRESS", "TELEPHONE", "MEASUREMENT", "IDENTIFICATION" };
    for (categories, 0..) |name, i| {
        std.debug.assert(@field(c, "LC_" ++ name) == i);
        if (i != 6) std.debug.assert(@field(c, "LC_" ++ name ++ "_MASK") == @as(c_int, 1) << i);
    }
    std.debug.assert(c.LC_ALL_MASK == 0x1fbf);
    std.debug.assert(@sizeOf(Locale) == 8 and @sizeOf(c.wchar_t) == 4 and @sizeOf(c_longdouble) == 16);
    std.debug.assert(@sizeOf(Conventions) == 96 and @alignOf(Conventions) == 8);
    for (.{ "decimal_point", "thousands_sep", "grouping", "int_curr_symbol", "currency_symbol", "mon_decimal_point", "mon_thousands_sep", "mon_grouping", "positive_sign", "negative_sign" }, 0..) |name, i| {
        std.debug.assert(@offsetOf(Conventions, name) == i * 8);
    }
    for (.{ "int_frac_digits", "frac_digits", "p_cs_precedes", "p_sep_by_space", "n_cs_precedes", "n_sep_by_space", "p_sign_posn", "n_sign_posn", "int_p_cs_precedes", "int_p_sep_by_space", "int_n_cs_precedes", "int_n_sep_by_space", "int_p_sign_posn", "int_n_sign_posn" }, 0..) |name, i| {
        std.debug.assert(@offsetOf(Conventions, name) == 80 + i);
    }
}

// Locale handles are created, used and freed by firmware libc. No mbstate_t
// or private locale structure is passed across the guest boundary.
pub fn lookup(name: []const u8) ?usize {
    if (std.mem.eql(u8, name, "localeconv")) return @intFromPtr(&bionic_localeconv);
    inline for (.{ "btowc", "wctob" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(@This(), symbol));
    }
    inline for (.{
        "newlocale",  "uselocale",   "freelocale", "setlocale",
        "strftime_l", "strcoll_l",   "strxfrm_l",  "wcscoll_l",
        "wcsxfrm_l",  "iswlower_l",  "iswspace_l", "iswprint_l",
        "iswcntrl_l", "iswupper_l",  "iswalpha_l", "iswdigit_l",
        "iswpunct_l", "iswxdigit_l", "iswblank_l", "towupper_l",
        "towlower_l", "strtoll_l",   "strtoull_l", "strtold_l",
        "towlower",   "strtold",     "wcstoul",    "wcstoll",
        "wcstoull",   "wcstof",      "wcstod",     "wcstold",
        "wcstol",     "swprintf",
    }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(c, symbol));
    }
    return null;
}
