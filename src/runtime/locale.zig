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
    @cInclude("errno.h");
});

pub const Locale = ?*opaque {};
pub const Conventions = c.struct_lconv;
// Avoid glibc header inline aliases; bind the public exported symbols.
extern "c" fn btowc(c_int) u32;
extern "c" fn wctob(u32) c_int;

const global: Locale = @ptrFromInt(std.math.maxInt(usize));
const Encoding = extern struct { width: usize };
var global_utf8 = std.atomic.Value(bool).init(true);
threadlocal var selected: Locale = null;

fn mode(name: [*:0]const u8) ?bool {
    const text = std.mem.span(name);
    if (std.mem.eql(u8, text, "C") or std.mem.eql(u8, text, "POSIX")) return false;
    if (text.len == 0 or std.mem.eql(u8, text, "C.UTF-8") or std.mem.eql(u8, text, "en_US.UTF-8")) return true;
    std.c._errno().* = c.ENOENT;
    return null;
}

pub export fn bionic_newlocale(mask: c_int, name: ?[*:0]const u8, _: Locale) Locale {
    if (mask & ~@as(c_int, 0x1fbf) != 0 or name == null) {
        std.c._errno().* = c.EINVAL;
        return null;
    }
    const utf8 = mode(name.?) orelse return null;
    // Android ignores base and uses the name's encoding even for a zero mask.
    const handle = std.heap.c_allocator.create(Encoding) catch {
        std.c._errno().* = c.ENOMEM;
        return null;
    };
    handle.* = .{ .width = if (utf8) 4 else 1 };
    return @ptrCast(handle);
}

pub export fn bionic_freelocale(handle: Locale) void {
    if (handle) |value| std.heap.c_allocator.destroy(@as(*Encoding, @ptrCast(@alignCast(value))));
}

pub export fn bionic_setlocale(category: c_int, name: ?[*:0]const u8) ?[*:0]const u8 {
    if (category < 0 or category > 12) {
        std.c._errno().* = c.EINVAL;
        return null;
    }
    const requested: ?bool = if (name) |text| mode(text) orelse return null else null;
    if (requested) |utf8| {
        global_utf8.store(utf8, .release);
    }
    return if (global_utf8.load(.acquire)) "C.UTF-8" else "C";
}

pub export fn bionic_uselocale(next: Locale) Locale {
    const previous = selected orelse global;
    if (next != null) selected = next;
    return previous;
}

pub export fn bionic___ctype_get_mb_cur_max() usize {
    const current = bionic_uselocale(null) orelse return 0;
    if (current == global) return if (global_utf8.load(.acquire)) 4 else 1;
    return @as(*const Encoding, @ptrCast(@alignCast(current))).width;
}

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

// Like bionic's aliases, the _l entry points ignore their final locale argument.
// AArch64 passes that argument in a spare register; firmware never sees a guest
// handle as a native locale object. Its C locale is not changed by these APIs.
pub fn lookup(name: []const u8) ?usize {
    inline for (.{ "newlocale", "freelocale", "setlocale", "uselocale", "__ctype_get_mb_cur_max" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(@This(), "bionic_" ++ symbol));
    }
    if (std.mem.eql(u8, name, "localeconv")) return @intFromPtr(&bionic_localeconv);
    inline for (.{ "btowc", "wctob" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(@This(), symbol));
    }
    inline for (.{
        "strftime_l",
        "strcoll_l",
        "strxfrm_l",
        "wcscoll_l",
        "wcsxfrm_l",
        "iswlower_l",
        "iswspace_l",
        "iswprint_l",
        "iswcntrl_l",
        "iswupper_l",
        "iswalpha_l",
        "iswdigit_l",
        "iswpunct_l",
        "iswxdigit_l",
        "iswblank_l",
        "towupper_l",
        "towlower_l",
        "strtoll_l",
        "strtoull_l",
        "strtold_l",
        "towlower",
        "strtold",
        "wcstoul",
        "wcstoll",
        "wcstoull",
        "wcstof",
        "wcstod",
        "wcstold",
        "wcstol",
        "swprintf",
    }) |symbol| {
        const native = comptime if (std.mem.endsWith(u8, symbol, "_l")) symbol[0 .. symbol.len - 2] else symbol;
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(c, native));
    }
    return null;
}
