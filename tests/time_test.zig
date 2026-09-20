const std = @import("std");
const time = @import("time");
const c = @cImport({
    @cInclude("errno.h");
});
const equal = std.testing.expectEqual;
fn function(comptime T: type, name: []const u8) T {
    return @ptrFromInt(time.lookup(name) orelse @panic("missing time import"));
}
const Clock = *const fn (c_int, *time.Timespec) callconv(.c) c_int;
const Sleep = *const fn (*const time.Timespec, ?*time.Timespec) callconv(.c) c_int;
const Calendar = *const fn (*const i64, *time.Calendar) callconv(.c) ?*time.Calendar;

test "monotonic sleep and clock errors retain nanosecond semantics" {
    const clock = function(Clock, "clock_gettime");
    var before: time.Timespec = undefined;
    var after: time.Timespec = undefined;
    try equal(0, clock(1, &before));
    const delay = time.Timespec{ .tv_sec = 0, .tv_nsec = 2000000 };
    try equal(0, function(Sleep, "nanosleep")(&delay, null));
    try equal(0, clock(1, &after));
    const elapsed = (after.tv_sec - before.tv_sec) * 1000000000 + after.tv_nsec - before.tv_nsec;
    try std.testing.expect(elapsed >= delay.tv_nsec);
    var resolution: time.Timespec = undefined;
    try equal(0, function(Clock, "clock_getres")(1, &resolution));
    try std.testing.expect(resolution.tv_sec > 0 or resolution.tv_nsec > 0);
    const invalid = time.Timespec{ .tv_sec = 0, .tv_nsec = 1000000000 };
    try equal(-1, function(Sleep, "nanosleep")(&invalid, null));
    try equal(c.EINVAL, std.c._errno().*);
    try equal(-1, clock(123456, &after));
    try equal(c.EINVAL, std.c._errno().*);
}

test "calendar layout preserves post-2038 dates and firmware timezone" {
    const timestamp: i64 = 2208988800;
    var utc: time.Calendar = undefined;
    try equal(&utc, function(Calendar, "gmtime_r")(&timestamp, &utc).?);
    try equal(140, utc.tm_year);
    try equal(0, utc.tm_mon);
    try equal(1, utc.tm_mday);
    try equal(0, utc.tm_hour);
    try equal(0, utc.tm_gmtoff);
    var text: [64]u8 = undefined;
    const format = function(*const fn ([*]u8, usize, [*:0]const u8, *const time.Calendar) callconv(.c) usize, "strftime");
    const length = format(&text, text.len, "%Y-%m-%d %H:%M:%S", &utc);
    try std.testing.expectEqualStrings("2040-01-01 00:00:00", text[0..length]);
    var local: time.Calendar = undefined;
    _ = function(Calendar, "localtime_r")(&timestamp, &local) orelse return error.LocalTimeFailed;
    try equal(timestamp, function(*const fn (*time.Calendar) callconv(.c) i64, "mktime")(&local));
    try equal(0.5, function(*const fn (i64, i64) callconv(.c) f64, "difftime")(timestamp + 1, timestamp) / 2);
}

test "wall clock functions agree within a sampling interval" {
    const clock = function(Clock, "clock_gettime");
    var before: time.Timespec = undefined;
    var after: time.Timespec = undefined;
    var wall: time.Timeval = undefined;
    try equal(0, clock(0, &before));
    try equal(0, function(*const fn (*time.Timeval, ?*anyopaque) callconv(.c) c_int, "gettimeofday")(&wall, null));
    var stored: i64 = 0;
    const seconds = function(*const fn (?*i64) callconv(.c) i64, "time")(&stored);
    try equal(stored, seconds);
    try equal(0, clock(0, &after));
    try std.testing.expect(wall.tv_sec >= before.tv_sec and wall.tv_sec <= after.tv_sec);
    try std.testing.expect(wall.tv_usec >= 0 and wall.tv_usec < 1000000);
    try std.testing.expect(seconds >= before.tv_sec and seconds <= after.tv_sec);
    try equal(null, time.lookup("clock_settime"));
}
