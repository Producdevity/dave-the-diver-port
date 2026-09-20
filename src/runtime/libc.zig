const std = @import("std");
const c = @cImport({
    // Resolve exported C symbols, not glibc's fortified inline header wrappers.
    @cUndef("_FORTIFY_SOURCE");
    @cDefine("_FORTIFY_SOURCE", "0");
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("stdlib.h");
    @cInclude("string.h");
    @cInclude("strings.h");
    @cInclude("malloc.h");
    @cInclude("math.h");
    @cInclude("stdio.h");
    @cInclude("wchar.h");
});

extern "c" fn __cxa_atexit(destructor: *const fn (?*anyopaque) callconv(.c) void, argument: ?*anyopaque, dso: ?*anyopaque) c_int;
extern "c" fn __cxa_finalize(dso: ?*anyopaque) void;
extern "c" fn __register_atfork(prepare: ?*const fn () callconv(.c) void, parent: ?*const fn () callconv(.c) void, child: ?*const fn () callconv(.c) void, dso: ?*anyopaque) c_int;
extern "c" fn __stack_chk_fail() noreturn;
extern "c" fn __xpg_strerror_r(number: c_int, buffer: [*]u8, size: usize) c_int;

pub export fn bionic___errno() *c_int {
    return std.c._errno();
}

pub export fn bionic_strerror_r(number: c_int, buffer: [*]u8, size: usize) c_int {
    return __xpg_strerror_r(number, buffer, size);
}

pub export fn bionic___gnu_strerror_r(number: c_int, buffer: [*]u8, size: usize) [*:0]u8 {
    return c.strerror_r(number, buffer, size);
}

pub export fn bionic_strlcpy(destination: [*]u8, source: [*:0]const u8, capacity: usize) usize {
    const text = std.mem.span(source);
    if (capacity != 0) {
        const count = @min(text.len, capacity - 1);
        @memcpy(destination[0..count], text[0..count]);
        destination[count] = 0;
    }
    return text.len;
}

// Only APIs with matching Linux AArch64 calling conventions and value layouts.
// FILE, locale, stat, directory, jump-buffer and synchronization objects need adapters.
pub fn lookup(name: []const u8) ?usize {
    inline for (.{ "__cxa_atexit", "__cxa_finalize", "__register_atfork", "__stack_chk_fail" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(@This(), symbol));
    }
    inline for (.{ "__errno", "strerror_r", "__gnu_strerror_r", "strlcpy" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(@This(), "bionic_" ++ symbol));
    }
    inline for (.{
        "malloc",    "calloc",     "realloc",    "free",    "posix_memalign", "memalign",
        "memchr",    "memrchr",    "memcmp",     "memcpy",  "memmove",        "memset",
        "strlen",    "strnlen",    "strchr",     "strrchr", "strstr",         "strcasestr",
        "strcmp",    "strncmp",    "strcasecmp", "strcpy",  "strncpy",        "strcat",
        "strncat",   "strcspn",    "strspn",     "strdup",  "strtok_r",       "strerror",
        "wcslen",    "wmemchr",    "wmemcmp",    "atoi",    "atol",           "strtol",
        "strtoll",   "strtoul",    "strtoull",   "strtof",  "strtod",         "bsearch",
        "qsort",     "div",        "snprintf",   "sprintf", "sscanf",         "vasprintf",
        "vsnprintf", "vsscanf",    "printf",     "vprintf", "puts",           "abort",
        "exit",      "acos",       "acosf",      "asin",    "asinf",          "atan",
        "atanf",     "atan2",      "atan2f",     "cbrtf",   "cos",            "cosf",
        "cosh",      "exp",        "expf",       "exp2",    "exp2f",          "fmod",
        "fmodf",     "hypot",      "hypotf",     "ldexp",   "ldexpf",         "log",
        "logf",      "log10",      "log10f",     "log2f",   "logb",           "modf",
        "modff",     "nearbyintf", "nextafter",  "pow",     "powf",           "scalbn",
        "sin",       "sinf",       "sincos",     "sincosf", "sinh",           "sqrtf",
        "tan",       "tanf",       "tanh",       "tanhf",
    }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(c, symbol));
    }
    return null;
}
