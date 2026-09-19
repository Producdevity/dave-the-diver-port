const std = @import("std");
const allocator = std.heap.c_allocator;

const invalid_argument = -898;
const invalid_state = -895;
const unavailable = -889;
const no_memory = -887;
const timed_out = -885;
const opened = 2;
const started = 4;
const paused = 6;
const flushed = 8;
const stopped = 10;

pub const Callback = *const fn (*Stream, ?*anyopaque, [*]u8, i32) callconv(.c) i32;
const ErrorCallback = *const fn (*Stream, ?*anyopaque, i32) callconv(.c) void;

pub const Builder = struct {
    rate: i32 = 48000,
    channels: i32 = 2,
    format: i32 = 2,
    frames: i32 = 512,
    capacity: i32 = 0,
    direction: i32 = 0,
    device: i32 = 0,
    sharing: i32 = 1,
    performance: i32 = 10,
    session: i32 = -1,
    callback: ?Callback = null,
    user: ?*anyopaque = null,
    error_callback: ?ErrorCallback = null,
    error_user: ?*anyopaque = null,
};

pub const Stream = struct {
    config: Builder,
    device: u32,
    size: i32,
    state: std.atomic.Value(i32) = std.atomic.Value(i32).init(opened),
    written: std.atomic.Value(i64) = std.atomic.Value(i64).init(0),
};

const AudioSpec = extern struct {
    freq: c_int,
    format: u16,
    channels: u8,
    silence: u8 = 0,
    samples: u16,
    padding: u16 = 0,
    size: u32 = 0,
    callback: *const fn (?*anyopaque, [*]u8, c_int) callconv(.c) void,
    userdata: ?*anyopaque,
};

const Sdl = struct {
    library: std.DynLib,
    init: *const fn (u32) callconv(.c) c_int,
    quit: *const fn (u32) callconv(.c) void,
    open: *const fn (?[*:0]const u8, c_int, *const AudioSpec, *AudioSpec, c_int) callconv(.c) u32,
    close: *const fn (u32) callconv(.c) void,
    pause: *const fn (u32, c_int) callconv(.c) void,
};
var sdl: ?Sdl = null;
var sdl_once = std.once(loadSdl);

fn loadSdl() void {
    var library = std.DynLib.open("libSDL2-2.0.so.0") catch return;
    const fields = .{ "init", "quit", "open", "close", "pause" };
    const names = .{ "SDL_InitSubSystem", "SDL_QuitSubSystem", "SDL_OpenAudioDevice", "SDL_CloseAudioDevice", "SDL_PauseAudioDevice" };
    var api: Sdl = undefined;
    api.library = library;
    inline for (fields, names) |field, name| {
        @field(api, field) = library.lookup(@TypeOf(@field(api, field)), name) orelse {
            library.close();
            return;
        };
    }
    sdl = api;
}

fn render(user: ?*anyopaque, data: [*]u8, length: c_int) callconv(.c) void {
    const stream: *Stream = @ptrCast(@alignCast(user.?));
    const bytes: usize = @intCast(length);
    @memset(data[0..bytes], 0);
    if (stream.state.load(.acquire) != started) return;
    const sample_bytes: usize = if (stream.config.format == 1) 2 else 4;
    const frames: i32 = @intCast(bytes / (sample_bytes * @as(usize, @intCast(stream.config.channels))));
    if (stream.config.callback.?(stream, stream.config.user, data, frames) != 0) {
        stream.state.store(stopped, .release);
        @memset(data[0..bytes], 0);
        return;
    }
    _ = stream.written.fetchAdd(frames, .release);
}

pub export fn AAudio_createStreamBuilder(output: **Builder) i32 {
    const builder = allocator.create(Builder) catch return no_memory;
    builder.* = .{};
    output.* = builder;
    return 0;
}

pub export fn AAudioStreamBuilder_delete(builder: *Builder) i32 {
    allocator.destroy(builder);
    return 0;
}

pub export fn AAudioStreamBuilder_openStream(builder: *Builder, output: **Stream) i32 {
    const config = builder.*;
    if (config.rate < 8000 or config.rate > 192000 or config.channels < 1 or config.channels > 8 or
        (config.format != 1 and config.format != 2) or config.direction != 0 or
        config.device != 0 or config.callback == null or config.frames < 1 or config.frames > 16384)
        return invalid_argument;
    sdl_once.call();
    const api = sdl orelse return unavailable;
    if (api.init(0x10) != 0) return unavailable;
    const stream = allocator.create(Stream) catch {
        api.quit(0x10);
        return no_memory;
    };
    stream.* = .{ .config = config, .device = 0, .size = config.frames };
    const desired = AudioSpec{
        .freq = config.rate,
        .format = if (config.format == 1) 0x8010 else 0x8120,
        .channels = @intCast(config.channels),
        .samples = @intCast(config.frames),
        .callback = render,
        .userdata = stream,
    };
    var obtained: AudioSpec = undefined;
    stream.device = api.open(null, 0, &desired, &obtained, 0);
    if (stream.device == 0) {
        allocator.destroy(stream);
        api.quit(0x10);
        return unavailable;
    }
    stream.config.frames = obtained.samples;
    stream.config.capacity = obtained.samples;
    stream.size = obtained.samples;
    output.* = stream;
    return 0;
}

pub export fn AAudioStream_close(stream: *Stream) i32 {
    sdl.?.close(stream.device);
    sdl.?.quit(0x10);
    allocator.destroy(stream);
    return 0;
}

pub export fn AAudioStream_requestStart(stream: *Stream) i32 {
    if (stream.state.load(.acquire) == started) return invalid_state;
    stream.state.store(started, .release);
    sdl.?.pause(stream.device, 0);
    return 0;
}

fn pause(stream: *Stream, state: i32) i32 {
    sdl.?.pause(stream.device, 1);
    stream.state.store(state, .release);
    return 0;
}

pub export fn AAudioStream_requestStop(stream: *Stream) i32 {
    return pause(stream, stopped);
}
pub export fn AAudioStream_requestPause(stream: *Stream) i32 {
    return pause(stream, paused);
}
pub export fn AAudioStream_requestFlush(stream: *Stream) i32 {
    if (stream.state.load(.acquire) == started) return invalid_state;
    return pause(stream, flushed);
}
pub export fn AAudioStream_getState(stream: *Stream) i32 {
    return stream.state.load(.acquire);
}
pub export fn AAudioStream_waitForStateChange(stream: *Stream, previous: i32, next: *i32, timeout: i64) i32 {
    var timer = std.time.Timer.start() catch return unavailable;
    while (true) {
        next.* = stream.state.load(.acquire);
        if (next.* != previous) return 0;
        if (timeout <= 0 or timer.read() >= @as(u64, @intCast(timeout))) return timed_out;
        std.Thread.sleep(std.time.ns_per_ms);
    }
}
pub export fn AAudioStream_setBufferSizeInFrames(stream: *Stream, frames: i32) i32 {
    if (frames < 0) return invalid_argument;
    // SDL owns the callback buffer; its size stays fixed until the device closes.
    return stream.size;
}
pub export fn AAudioStream_getBufferSizeInFrames(stream: *Stream) i32 {
    return stream.size;
}
pub export fn AAudioStream_getBufferCapacityInFrames(stream: *Stream) i32 {
    return stream.config.capacity;
}
pub export fn AAudioStream_getFramesPerBurst(stream: *Stream) i32 {
    return stream.config.frames;
}
pub export fn AAudioStream_getFramesWritten(stream: *Stream) i64 {
    return stream.written.load(.acquire);
}
pub export fn AAudioStream_getXRunCount(_: *Stream) i32 {
    return 0;
}
pub export fn AAudioStream_getDeviceId(_: *Stream) i32 {
    return 0;
}
pub export fn AAudioStream_getSessionId(_: *Stream) i32 {
    return -1;
}
pub export fn AAudioStream_isMMapUsed(_: *Stream) bool {
    return false;
}
pub export fn AAudioStreamBuilder_setDataCallback(builder: *Builder, callback: ?Callback, user: ?*anyopaque) void {
    builder.callback = callback;
    builder.user = user;
}
pub export fn AAudioStreamBuilder_setErrorCallback(builder: *Builder, callback: ?ErrorCallback, user: ?*anyopaque) void {
    builder.error_callback = callback;
    builder.error_user = user;
}
pub export fn AAudioStreamBuilder_setSampleRate(builder: *Builder, value: i32) void {
    builder.rate = if (value == 0) 48000 else value;
}
pub export fn AAudioStreamBuilder_setChannelCount(builder: *Builder, value: i32) void {
    builder.channels = if (value == 0) 2 else value;
}
pub export fn AAudioStreamBuilder_setFormat(builder: *Builder, value: i32) void {
    builder.format = if (value == 0) 2 else value;
}
pub export fn AAudioStreamBuilder_setBufferCapacityInFrames(builder: *Builder, value: i32) void {
    builder.capacity = value;
}
pub export fn AAudioStreamBuilder_setFramesPerDataCallback(builder: *Builder, value: i32) void {
    builder.frames = if (value == 0) 512 else value;
}
pub export fn AAudioStreamBuilder_setDirection(builder: *Builder, value: i32) void {
    builder.direction = value;
}
pub export fn AAudioStreamBuilder_setDeviceId(builder: *Builder, value: i32) void {
    builder.device = value;
}
pub export fn AAudioStreamBuilder_setSharingMode(builder: *Builder, value: i32) void {
    builder.sharing = value;
}
pub export fn AAudioStreamBuilder_setPerformanceMode(builder: *Builder, value: i32) void {
    builder.performance = value;
}
pub export fn AAudioStreamBuilder_setSessionId(builder: *Builder, value: i32) void {
    builder.session = value;
}
