const std = @import("std");

pub const Stream = extern struct {
    next_in: ?[*]const u8 = null,
    avail_in: c_uint = 0,
    total_in: c_ulong = 0,
    next_out: ?[*]u8 = null,
    avail_out: c_uint = 0,
    total_out: c_ulong = 0,
    msg: ?[*:0]const u8 = null,
    state: ?*anyopaque = null,
    zalloc: ?*const fn (?*anyopaque, c_uint, c_uint) callconv(.c) ?*anyopaque = null,
    zfree: ?*const fn (?*anyopaque, ?*anyopaque) callconv(.c) void = null,
    @"opaque": ?*anyopaque = null,
    data_type: c_int = 0,
    adler: c_ulong = 0,
    reserved: c_ulong = 0,
};

comptime {
    if (@import("builtin").cpu.arch != .aarch64 or @import("builtin").os.tag != .linux)
        @compileError("zlib forwarding requires the Linux AArch64 ABI");
    std.debug.assert(@sizeOf(Stream) == 112 and @alignOf(Stream) == 8);
    for (.{ "next_in", "avail_in", "total_in", "next_out", "avail_out", "total_out", "msg", "state", "zalloc", "zfree", "opaque", "data_type", "adler", "reserved" }, .{ 0, 8, 16, 24, 32, 40, 48, 56, 64, 72, 80, 88, 96, 104 }) |field, offset| {
        std.debug.assert(@offsetOf(Stream, field) == offset);
    }
}

const Api = struct {
    library: std.DynLib,
    inflateInit2_: *const fn (?*Stream, c_int, ?[*:0]const u8, c_int) callconv(.c) c_int,
    inflate: *const fn (?*Stream, c_int) callconv(.c) c_int,
    inflateEnd: *const fn (?*Stream) callconv(.c) c_int,
};
var api: ?Api = null;
var once = std.once(load);

fn load() void {
    var library = std.DynLib.open("libz.so.1") catch return;
    var result: Api = undefined;
    result.library = library;
    inline for (.{ "inflateInit2_", "inflate", "inflateEnd" }) |name| {
        @field(result, name) = library.lookup(@TypeOf(@field(result, name)), name) orelse {
            library.close();
            return;
        };
    }
    // Guest imports retain these addresses until process shutdown.
    api = result;
}

pub fn lookup(name: []const u8) ?usize {
    inline for (.{ "inflateInit2_", "inflate", "inflateEnd" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) {
            once.call();
            return if (api) |loaded| @intFromPtr(@field(loaded, symbol)) else null;
        }
    }
    return null;
}
