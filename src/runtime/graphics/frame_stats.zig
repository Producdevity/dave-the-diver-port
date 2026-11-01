const std = @import("std");

// DAVE_FRAME_STATS=1 logs presented-frame interval percentiles (ms) every 10 seconds and every
// frame interval of at least 250 ms with its CLOCK_MONOTONIC end time.
const window_ns: u64 = 10 * std.time.ns_per_s;
const capacity = 2048;

var enabled: ?bool = null;
var last: u64 = 0;
var window_start: u64 = 0;
var intervals: [capacity]u32 = undefined;
var swaps: [capacity]u32 = undefined;
var swap_started: u64 = 0;
var count: usize = 0;

fn now() u64 {
    const ts = std.posix.clock_gettime(.MONOTONIC) catch return 0;
    return @as(u64, @intCast(ts.sec)) * std.time.ns_per_s + @as(u64, @intCast(ts.nsec));
}

fn percentile(sorted: []const u32, p: usize) u32 {
    return sorted[@min(sorted.len - 1, sorted.len * p / 100)];
}

fn report(elapsed: u64) void {
    const swap_sorted = swaps[0..count];
    std.mem.sort(u32, swap_sorted, {}, std.sort.asc(u32));
    const sorted = intervals[0..count];
    std.mem.sort(u32, sorted, {}, std.sort.asc(u32));
    var over34: usize = 0;
    var over50: usize = 0;
    var over100: usize = 0;
    var over500: usize = 0;
    var stalled: u64 = 0;
    for (sorted) |us| {
        if (us > 34_000) over34 += 1;
        if (us > 50_000) over50 += 1;
        if (us > 100_000) {
            over100 += 1;
            stalled += us;
        }
        if (us > 500_000) over500 += 1;
    }
    const fps = @as(f64, @floatFromInt(count)) * 1e9 / @as(f64, @floatFromInt(elapsed));
    std.debug.print("Frame stats frames={d} fps={d:.1} p50={d} p90={d} p99={d} max={d} over34={d} over50={d} over100={d} over500={d} stalled_ms={d} swap_p50_us={d} swap_p90_us={d} interval={d}\n", .{
        count,
        fps,
        percentile(sorted, 50) / 1000,
        percentile(sorted, 90) / 1000,
        percentile(sorted, 99) / 1000,
        sorted[sorted.len - 1] / 1000,
        over34,
        over50,
        over100,
        over500,
        stalled / 1000,
        percentile(swap_sorted, 50),
        percentile(swap_sorted, 90),
        swap_interval,
    });
}

var swap_interval: c_int = -1;
export fn dave_frame_swap_begin(interval: c_int) void {
    if (enabled orelse false) swap_started = now();
    swap_interval = interval;
}

export fn dave_frame_presented() void {
    if (enabled == null) enabled = std.posix.getenv("DAVE_FRAME_STATS") != null;
    if (!enabled.?) return;
    const t = now();
    if (last == 0) {
        last = t;
        window_start = t;
        return;
    }
    const interval_us = (t - last) / 1000;
    if (interval_us >= 250_000)
        std.debug.print("Frame stall ms={d} at={d}.{d:0>3}\n", .{ interval_us / 1000, t / std.time.ns_per_s, t / std.time.ns_per_ms % 1000 });
    if (count < capacity) {
        intervals[count] = @intCast(@min(interval_us, std.math.maxInt(u32)));
        swaps[count] = if (swap_started != 0 and t > swap_started) @intCast(@min((t - swap_started) / 1000, std.math.maxInt(u32))) else 0;
        count += 1;
    }
    last = t;
    if (t - window_start >= window_ns or count == capacity) {
        if (count > 0) report(t - window_start);
        count = 0;
        window_start = t;
    }
}
