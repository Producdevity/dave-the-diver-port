const std = @import("std");
const c = @cImport({
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("time.h");
    @cInclude("sys/time.h");
    @cInclude("unistd.h");
});

pub const Timespec = c.struct_timespec;
pub const Timeval = c.struct_timeval;
pub const Calendar = c.struct_tm;

fn layout(comptime T: type, comptime size: usize, comptime fields: anytype) void {
    if (@sizeOf(T) != size or @alignOf(T) != 8) @compileError("Unsupported Android time ABI layout");
    inline for (std.meta.fields(@TypeOf(fields))) |field| {
        if (@offsetOf(T, field.name) != @field(fields, field.name))
            @compileError("Unsupported Android time ABI field: " ++ field.name);
    }
}

comptime {
    if (@import("builtin").cpu.arch != .aarch64 or @import("builtin").os.tag != .linux)
        @compileError("Time forwarding requires Linux AArch64");
    layout(Timespec, 16, .{ .tv_sec = 0, .tv_nsec = 8 });
    layout(Timeval, 16, .{ .tv_sec = 0, .tv_usec = 8 });
    layout(Calendar, 56, .{ .tm_sec = 0, .tm_min = 4, .tm_hour = 8, .tm_mday = 12, .tm_mon = 16, .tm_year = 20, .tm_wday = 24, .tm_yday = 28, .tm_isdst = 32, .tm_gmtoff = 40, .tm_zone = 48 });
    std.debug.assert(@sizeOf(c.time_t) == 8 and @sizeOf(c.clock_t) == 8);
    std.debug.assert(c.CLOCKS_PER_SEC == 1000000);
    std.debug.assert(c.CLOCK_REALTIME == 0 and c.CLOCK_MONOTONIC == 1);
    std.debug.assert(c.CLOCK_PROCESS_CPUTIME_ID == 2 and c.CLOCK_THREAD_CPUTIME_ID == 3);
    std.debug.assert(c.CLOCK_MONOTONIC_RAW == 4 and c.CLOCK_REALTIME_COARSE == 5);
    std.debug.assert(c.CLOCK_MONOTONIC_COARSE == 6 and c.CLOCK_BOOTTIME == 7);
}

pub fn lookup(name: []const u8) ?usize {
    inline for (.{ "time", "gettimeofday", "clock_gettime", "clock_getres", "clock", "nanosleep", "usleep", "gmtime", "gmtime_r", "localtime", "localtime_r", "mktime", "difftime", "strftime" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(c, symbol));
    }
    return null;
}
