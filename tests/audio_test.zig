const std = @import("std");
const audio = @import("aaudio");
const expect = std.testing.expect;
const equal = std.testing.expectEqual;
extern "c" fn setenv([*:0]const u8, [*:0]const u8, c_int) c_int;

fn requireDummyDriver() !void {
    var library = try std.DynLib.open("libSDL2-2.0.so.0");
    defer library.close();
    const count = library.lookup(*const fn () callconv(.c) c_int, "SDL_GetNumAudioDrivers") orelse return error.MissingSdlSymbol;
    const name = library.lookup(*const fn (c_int) callconv(.c) ?[*:0]const u8, "SDL_GetAudioDriver") orelse return error.MissingSdlSymbol;
    var index: c_int = 0;
    while (index < count()) : (index += 1) {
        if (name(index)) |driver| {
            if (std.mem.eql(u8, std.mem.span(driver), "dummy")) return;
        }
    }
    return error.SkipZigTest;
}

const Context = struct {
    count: std.atomic.Value(u32) = std.atomic.Value(u32).init(0),
    stop: std.atomic.Value(bool) = std.atomic.Value(bool).init(false),
    wrong_frames: std.atomic.Value(bool) = std.atomic.Value(bool).init(false),
    format: i32 = 2,
    frames: i32 = 128,
};

fn fill(_: *audio.Stream, user: ?*anyopaque, data: [*]u8, frames: i32) callconv(.c) i32 {
    const context: *Context = @ptrCast(@alignCast(user.?));
    if (context.stop.load(.acquire)) return 1;
    if (frames != context.frames) context.wrong_frames.store(true, .release);
    const size: usize = @intCast(frames * 2 * @as(i32, if (context.format == 1) 2 else 4));
    @memset(data[0..size], 0x3f);
    _ = context.count.fetchAdd(1, .release);
    return 0;
}

fn builder(context: *Context) !*audio.Builder {
    // Every test uses SDL's dummy driver and never opens physical audio.
    try equal(@as(c_int, 0), setenv("SDL_AUDIODRIVER", "dummy", 1));
    var result: *audio.Builder = undefined;
    try equal(@as(i32, 0), audio.AAudio_createStreamBuilder(&result));
    audio.AAudioStreamBuilder_setDataCallback(result, fill, context);
    audio.AAudioStreamBuilder_setFramesPerDataCallback(result, context.frames);
    audio.AAudioStreamBuilder_setFormat(result, context.format);
    audio.AAudioStreamBuilder_setSampleRate(result, 24000);
    return result;
}

fn waitCallbacks(context: *Context, minimum: u32) !void {
    var timer = try std.time.Timer.start();
    while (context.count.load(.acquire) < minimum) {
        if (timer.read() > std.time.ns_per_s) return error.CallbackTimeout;
        std.Thread.sleep(std.time.ns_per_ms);
    }
}

test "invalid streams fail before opening a device" {
    var context = Context{};
    const config = try builder(&context);
    defer _ = audio.AAudioStreamBuilder_delete(config);
    var stream: *audio.Stream = undefined;
    audio.AAudioStreamBuilder_setDirection(config, 1);
    try equal(@as(i32, -898), audio.AAudioStreamBuilder_openStream(config, &stream));
    audio.AAudioStreamBuilder_setDirection(config, 0);
    audio.AAudioStreamBuilder_setFormat(config, 9);
    try equal(@as(i32, -898), audio.AAudioStreamBuilder_openStream(config, &stream));
    audio.AAudioStreamBuilder_setFormat(config, 2);
    audio.AAudioStreamBuilder_setChannelCount(config, 0);
    audio.AAudioStreamBuilder_setSampleRate(config, -1);
    try equal(@as(i32, -898), audio.AAudioStreamBuilder_openStream(config, &stream));
}

test "PCM streams advance and pause without callbacks after close" {
    try requireDummyDriver();
    for ([_]i32{ 1, 2 }) |format| {
        var context = Context{ .format = format };
        const config = try builder(&context);
        defer _ = audio.AAudioStreamBuilder_delete(config);
        var stream: *audio.Stream = undefined;
        try equal(@as(i32, 0), audio.AAudioStreamBuilder_openStream(config, &stream));
        var closed = false;
        defer if (!closed) {
            _ = audio.AAudioStream_close(stream);
        };
        try equal(@as(i32, 2), audio.AAudioStream_getState(stream));
        try equal(@as(i32, 0), audio.AAudioStream_requestStart(stream));
        try waitCallbacks(&context, 4);
        try equal(@as(i32, -895), audio.AAudioStream_requestFlush(stream));
        try equal(@as(i32, 0), audio.AAudioStream_requestPause(stream));
        const count = context.count.load(.acquire);
        const written = audio.AAudioStream_getFramesWritten(stream);
        std.Thread.sleep(25 * std.time.ns_per_ms);
        try equal(count, context.count.load(.acquire));
        try equal(@as(i64, count) * context.frames, written);
        try equal(@as(i32, 0), audio.AAudioStream_requestFlush(stream));
        try equal(@as(i32, 0), audio.AAudioStream_requestStart(stream));
        try waitCallbacks(&context, count + 3);
        try equal(@as(i32, 0), audio.AAudioStream_close(stream));
        closed = true;
        const final_count = context.count.load(.acquire);
        std.Thread.sleep(25 * std.time.ns_per_ms);
        try equal(final_count, context.count.load(.acquire));
        try expect(!context.wrong_frames.load(.acquire));
    }
}

test "callback stop changes state and restart resumes delivery" {
    try requireDummyDriver();
    var context = Context{};
    const config = try builder(&context);
    defer _ = audio.AAudioStreamBuilder_delete(config);
    var stream: *audio.Stream = undefined;
    try equal(@as(i32, 0), audio.AAudioStreamBuilder_openStream(config, &stream));
    defer _ = audio.AAudioStream_close(stream);
    var next: i32 = undefined;
    try equal(@as(i32, -885), audio.AAudioStream_waitForStateChange(stream, 2, &next, 0));
    try equal(@as(i32, 2), next);
    try equal(@as(i32, 0), audio.AAudioStream_requestStart(stream));
    try waitCallbacks(&context, 3);
    context.stop.store(true, .release);
    try equal(@as(i32, 0), audio.AAudioStream_waitForStateChange(stream, 4, &next, std.time.ns_per_s));
    try equal(@as(i32, 10), next);
    const count = context.count.load(.acquire);
    context.stop.store(false, .release);
    try equal(@as(i32, 0), audio.AAudioStream_requestStart(stream));
    try waitCallbacks(&context, count + 3);
    try equal(@as(i32, 0), audio.AAudioStream_requestStop(stream));
}
