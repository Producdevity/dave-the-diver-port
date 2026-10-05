const std = @import("std");
const c = @cImport({
    @cInclude("libavformat/avformat.h");
    @cInclude("libavcodec/avcodec.h");
});
const allocator = std.heap.c_allocator;
const invalid = -10004;
const operation = -10005;
const io_error = -10007;
const malformed = -10001;
const no_pts = std.math.minInt(i64);
const microseconds = c.AVRational{ .num = 1, .den = 1000000 };
const Api = struct {
    avformat_alloc_context: *const @TypeOf(c.avformat_alloc_context),
    avformat_open_input: *const @TypeOf(c.avformat_open_input),
    avformat_find_stream_info: *const @TypeOf(c.avformat_find_stream_info),
    avformat_close_input: *const @TypeOf(c.avformat_close_input),
    avio_alloc_context: *const @TypeOf(c.avio_alloc_context),
    avio_context_free: *const @TypeOf(c.avio_context_free),
    av_malloc: *const @TypeOf(c.av_malloc),
    av_free: *const @TypeOf(c.av_free),
    av_read_frame: *const @TypeOf(c.av_read_frame),
    av_seek_frame: *const @TypeOf(c.av_seek_frame),
    avformat_seek_file: *const @TypeOf(c.avformat_seek_file),
    av_packet_alloc: *const @TypeOf(c.av_packet_alloc),
    av_packet_free: *const @TypeOf(c.av_packet_free),
    av_packet_unref: *const @TypeOf(c.av_packet_unref),
    avcodec_parameters_alloc: *const @TypeOf(c.avcodec_parameters_alloc),
    avcodec_parameters_copy: *const @TypeOf(c.avcodec_parameters_copy),
    avcodec_parameters_free: *const @TypeOf(c.avcodec_parameters_free),
    av_rescale_q: *const @TypeOf(c.av_rescale_q),
    av_dict_get: *const @TypeOf(c.av_dict_get),
    avcodec_version: *const @TypeOf(c.avcodec_version),
    avformat_version: *const @TypeOf(c.avformat_version),
    avutil_version: *const @TypeOf(c.avutil_version),
};
var api: Api = undefined;
var library: ?std.DynLib = null;
var init_mutex: std.Thread.Mutex = .{};
var attempted = false;
fn initialize() bool {
    init_mutex.lock();
    defer init_mutex.unlock();
    if (attempted) return library != null;
    attempted = true;
    var lib = std.DynLib.open("libavformat.so.58") catch return false;
    inline for (@typeInfo(Api).@"struct".fields) |field| {
        @field(api, field.name) = lib.lookup(field.type, field.name) orelse {
            lib.close();
            return false;
        };
    }
    if (api.avcodec_version() >> 16 != 58 or api.avformat_version() >> 16 != 58 or api.avutil_version() >> 16 != 56) {
        lib.close();
        return false;
    }
    library = lib;
    std.debug.print("Media reader: firmware FFmpeg ABI58/56\n", .{});
    return true;
}
const Value = union(enum) { integer: i64, real: f32, string: [:0]u8 };
pub const Format = struct {
    values: std.StringHashMap(Value) = std.StringHashMap(Value).init(allocator),
    parameters: [*c]c.AVCodecParameters = null,
    fn put(self: *Format, key: []const u8, value: Value) !void {
        if (self.values.fetchRemove(key)) |old| {
            allocator.free(old.key);
            if (old.value == .string) allocator.free(old.value.string);
        }
        const owned = try allocator.dupe(u8, key);
        errdefer allocator.free(owned);
        try self.values.put(owned, value);
    }
    fn putString(self: *Format, key: []const u8, value: []const u8) !void {
        const owned = try allocator.dupeZ(u8, value);
        errdefer allocator.free(owned);
        try self.put(key, .{ .string = owned });
    }
};
pub fn AMediaFormat_new() callconv(.c) ?*Format {
    if (!initialize()) return null;
    const result = allocator.create(Format) catch return null;
    result.* = .{};
    return result;
}
pub fn AMediaFormat_delete(format: ?*Format) callconv(.c) c_int {
    const self = format orelse return invalid;
    var values = self.values.iterator();
    while (values.next()) |entry| {
        allocator.free(entry.key_ptr.*);
        if (entry.value_ptr.* == .string) allocator.free(entry.value_ptr.string);
    }
    self.values.deinit();
    if (self.parameters != null) api.avcodec_parameters_free(&self.parameters);
    allocator.destroy(self);
    return 0;
}
pub fn AMediaFormat_getInt32(format: ?*Format, key: [*:0]const u8, output: ?*i32) callconv(.c) bool {
    const self = format orelse return false;
    const target = output orelse return false;
    const value = self.values.get(std.mem.span(key)) orelse return false;
    if (value != .integer) return false;
    target.* = std.math.cast(i32, value.integer) orelse return false;
    return true;
}
pub fn AMediaFormat_getInt64(format: ?*Format, key: [*:0]const u8, output: ?*i64) callconv(.c) bool {
    const self = format orelse return false;
    const target = output orelse return false;
    const value = self.values.get(std.mem.span(key)) orelse return false;
    if (value != .integer) return false;
    target.* = value.integer;
    return true;
}
pub fn AMediaFormat_getFloat(format: ?*Format, key: [*:0]const u8, output: ?*f32) callconv(.c) bool {
    const self = format orelse return false;
    const target = output orelse return false;
    const value = self.values.get(std.mem.span(key)) orelse return false;
    if (value != .real) return false;
    target.* = value.real;
    return true;
}
pub fn AMediaFormat_getString(format: ?*Format, key: [*:0]const u8, output: ?*?[*:0]const u8) callconv(.c) bool {
    const self = format orelse return false;
    const target = output orelse return false;
    const value = self.values.get(std.mem.span(key)) orelse return false;
    if (value != .string) return false;
    target.* = value.string.ptr;
    return true;
}
pub const Extractor = struct {
    context: [*c]c.AVFormatContext = null,
    io: [*c]c.AVIOContext = null,
    packet: [*c]c.AVPacket = null,
    fd: c_int = -1,
    offset: u64 = 0,
    length: u64 = 0,
    position: u64 = 0,
    selected: []bool = &.{},
    valid_packet: bool = false,
    fn close(self: *Extractor) void {
        if (self.context != null) api.avformat_close_input(&self.context);
        if (self.io != null) {
            api.av_free(self.io.*.buffer);
            self.io.*.buffer = null;
            api.avio_context_free(&self.io);
        }
        if (self.fd >= 0) std.posix.close(self.fd);
        self.fd = -1;
        allocator.free(self.selected);
        self.selected = &.{};
        if (self.packet != null) api.av_packet_unref(self.packet);
        self.valid_packet = false;
    }
    fn sample(self: *Extractor) bool {
        if (self.context == null or std.mem.indexOfScalar(bool, self.selected, true) == null) return false;
        if (self.valid_packet) return true;
        while (api.av_read_frame(self.context, self.packet) >= 0) {
            const track = std.math.cast(usize, self.packet.*.stream_index) orelse {
                api.av_packet_unref(self.packet);
                continue;
            };
            if (track < self.selected.len and self.selected[track]) {
                self.valid_packet = true;
                return true;
            }
            api.av_packet_unref(self.packet);
        }
        return false;
    }
};
fn readPacket(raw: ?*anyopaque, bytes: [*c]u8, size: c_int) callconv(.c) c_int {
    const self: *Extractor = @ptrCast(@alignCast(raw.?));
    if (size <= 0) return -22;
    if (self.position >= self.length) return -541478725;
    const amount = @min(@as(usize, @intCast(size)), self.length - self.position);
    const count = std.posix.pread(self.fd, bytes[0..amount], self.offset + self.position) catch return -5;
    self.position += count;
    return if (count == 0) -541478725 else @intCast(count);
}
fn seekPacket(raw: ?*anyopaque, offset: i64, mode: c_int) callconv(.c) i64 {
    const self: *Extractor = @ptrCast(@alignCast(raw.?));
    if (mode & 0x10000 != 0) return @intCast(self.length);
    const base: i64 = switch (mode & ~@as(c_int, 0x20000)) {
        0 => 0,
        1 => @intCast(self.position),
        2 => @intCast(self.length),
        else => return -22,
    };
    const next = std.math.add(i64, base, offset) catch return -22;
    if (next < 0) return -22;
    self.position = @intCast(next);
    return next;
}
pub fn AMediaExtractor_new() callconv(.c) ?*Extractor {
    if (!initialize()) return null;
    const result = allocator.create(Extractor) catch return null;
    result.* = .{};
    result.packet = api.av_packet_alloc();
    if (result.packet == null) {
        allocator.destroy(result);
        return null;
    }
    return result;
}
pub fn AMediaExtractor_delete(extractor: ?*Extractor) callconv(.c) c_int {
    const self = extractor orelse return invalid;
    self.close();
    api.av_packet_free(&self.packet);
    allocator.destroy(self);
    return 0;
}
pub fn AMediaExtractor_setDataSourceFd(extractor: ?*Extractor, fd: c_int, offset: i64, length: i64) callconv(.c) c_int {
    const self = extractor orelse return invalid;
    if (offset < 0 or length <= 0) return invalid;
    if (self.context != null) return operation;
    const info = std.posix.fstat(fd) catch return io_error;
    if (!std.posix.S.ISREG(info.mode) or offset > info.size or length > info.size - offset) return invalid;
    self.fd = std.posix.dup(fd) catch return io_error;
    self.offset = @intCast(offset);
    self.length = @intCast(length);
    self.position = 0;
    var success = false;
    defer if (!success) self.close();
    const buffer = api.av_malloc(32768) orelse return io_error;
    self.io = api.avio_alloc_context(@ptrCast(buffer), 32768, 0, self, readPacket, null, seekPacket);
    if (self.io == null) {
        api.av_free(buffer);
        return io_error;
    }
    self.context = api.avformat_alloc_context();
    if (self.context == null) return io_error;
    self.context.*.pb = self.io;
    self.context.*.flags |= c.AVFMT_FLAG_CUSTOM_IO;
    if (api.avformat_open_input(&self.context, null, null, null) < 0 or api.avformat_find_stream_info(self.context, null) < 0) return malformed;
    if (self.context.*.nb_streams > 1024) return malformed;
    self.selected = allocator.alloc(bool, self.context.*.nb_streams) catch return io_error;
    @memset(self.selected, false);
    success = true;
    std.debug.print("Media source fd={d} offset={d} bytes={d} tracks={d}\n", .{ fd, offset, length, self.selected.len });
    return 0;
}
pub fn AMediaExtractor_setDataSource(extractor: ?*Extractor, path: [*:0]const u8) callconv(.c) c_int {
    const name = std.mem.span(path);
    const local = if (std.mem.startsWith(u8, name, "file://")) name[7..] else name;
    if (std.mem.indexOf(u8, local, "://") != null) return -10002;
    const file = std.fs.cwd().openFile(local, .{}) catch return io_error;
    defer file.close();
    const info = std.posix.fstat(file.handle) catch return io_error;
    return AMediaExtractor_setDataSourceFd(extractor, file.handle, 0, info.size);
}
pub fn AMediaExtractor_getTrackCount(extractor: ?*Extractor) callconv(.c) usize {
    return if (extractor) |self| self.selected.len else 0;
}
fn mime(id: c.enum_AVCodecID) []const u8 {
    return switch (id) {
        c.AV_CODEC_ID_H264 => "video/avc",
        c.AV_CODEC_ID_HEVC => "video/hevc",
        c.AV_CODEC_ID_MPEG4 => "video/mp4v-es",
        c.AV_CODEC_ID_VP8 => "video/x-vnd.on2.vp8",
        c.AV_CODEC_ID_VP9 => "video/x-vnd.on2.vp9",
        c.AV_CODEC_ID_AAC => "audio/mp4a-latm",
        c.AV_CODEC_ID_MP3 => "audio/mpeg",
        c.AV_CODEC_ID_VORBIS => "audio/vorbis",
        c.AV_CODEC_ID_OPUS => "audio/opus",
        else => "application/octet-stream",
    };
}
fn trackFormat(self: *Extractor, index: usize) !*Format {
    const stream = self.context.*.streams[index];
    const output = AMediaFormat_new() orelse return error.OutOfMemory;
    errdefer _ = AMediaFormat_delete(output);
    output.parameters = api.avcodec_parameters_alloc();
    if (output.parameters == null or api.avcodec_parameters_copy(output.parameters, stream.*.codecpar) < 0) return error.OutOfMemory;
    const params = output.parameters.*;
    try output.putString("mime", mime(params.codec_id));
    if (params.codec_type == c.AVMEDIA_TYPE_VIDEO) {
        try output.put("width", .{ .integer = params.width });
        try output.put("height", .{ .integer = params.height });
        const rate = stream.*.avg_frame_rate;
        if (rate.den > 0) try output.put("frame-rate", .{ .real = @as(f32, @floatFromInt(rate.num)) / @as(f32, @floatFromInt(rate.den)) });
    } else if (params.codec_type == c.AVMEDIA_TYPE_AUDIO) {
        try output.put("sample-rate", .{ .integer = params.sample_rate });
        try output.put("channel-count", .{ .integer = params.channels });
    }
    const duration = if (stream.*.duration != no_pts) api.av_rescale_q(stream.*.duration, stream.*.time_base, microseconds) else self.context.*.duration;
    if (duration != no_pts) try output.put("durationUs", .{ .integer = duration });
    const language = api.av_dict_get(stream.*.metadata, "language", null, 0);
    if (language != null) try output.putString("language", std.mem.span(language.*.value));
    std.debug.print("Media track={d} mime={s} duration_us={d}\n", .{ index, mime(params.codec_id), duration });
    return output;
}
pub fn AMediaExtractor_getTrackFormat(extractor: ?*Extractor, index: usize) callconv(.c) ?*Format {
    const self = extractor orelse return null;
    if (self.context == null or index >= self.selected.len) return null;
    return trackFormat(self, index) catch null;
}
pub fn AMediaExtractor_selectTrack(extractor: ?*Extractor, index: usize) callconv(.c) c_int {
    const self = extractor orelse return invalid;
    if (index >= self.selected.len) return invalid;
    self.selected[index] = true;
    return 0;
}
pub fn AMediaExtractor_unselectTrack(extractor: ?*Extractor, index: usize) callconv(.c) c_int {
    const self = extractor orelse return invalid;
    if (index >= self.selected.len) return invalid;
    self.selected[index] = false;
    if (self.valid_packet and self.packet.*.stream_index == index) {
        api.av_packet_unref(self.packet);
        self.valid_packet = false;
    }
    return 0;
}
pub fn AMediaExtractor_getSampleTrackIndex(extractor: ?*Extractor) callconv(.c) c_int {
    const self = extractor orelse return -1;
    return if (self.sample()) self.packet.*.stream_index else -1;
}
pub fn AMediaExtractor_getSampleTime(extractor: ?*Extractor) callconv(.c) i64 {
    const self = extractor orelse return -1;
    if (!self.sample()) return -1;
    const packet = self.packet.*;
    const pts = if (packet.pts != no_pts) packet.pts else packet.dts;
    return if (pts == no_pts) -1 else api.av_rescale_q(pts, self.context.*.streams[@intCast(packet.stream_index)].*.time_base, microseconds);
}
pub fn AMediaExtractor_getSampleSize(extractor: ?*Extractor) callconv(.c) isize {
    const self = extractor orelse return -1;
    return if (self.sample()) self.packet.*.size else -1;
}
pub fn AMediaExtractor_getSampleFlags(extractor: ?*Extractor) callconv(.c) u32 {
    const self = extractor orelse return 0;
    return if (self.sample() and self.packet.*.flags & c.AV_PKT_FLAG_KEY != 0) 1 else 0;
}
pub fn AMediaExtractor_readSampleData(extractor: ?*Extractor, output: [*]u8, capacity: usize) callconv(.c) isize {
    const self = extractor orelse return -1;
    if (!self.sample() or self.packet.*.size < 0) return -1;
    const length: usize = @intCast(self.packet.*.size);
    if (length > capacity) return -1;
    @memcpy(output[0..length], self.packet.*.data[0..length]);
    return @intCast(length);
}
pub fn AMediaExtractor_advance(extractor: ?*Extractor) callconv(.c) bool {
    const self = extractor orelse return false;
    if (!self.sample()) return false;
    api.av_packet_unref(self.packet);
    self.valid_packet = false;
    return self.sample();
}
pub fn AMediaExtractor_seekTo(extractor: ?*Extractor, position: i64, mode: c_int) callconv(.c) c_int {
    const self = extractor orelse return invalid;
    if (self.context == null or position < 0 or mode < 0 or mode > 2) return invalid;
    const track = std.mem.indexOfScalar(bool, self.selected, true) orelse return operation;
    const timestamp = api.av_rescale_q(position, microseconds, self.context.*.streams[track].*.time_base);
    const result = if (mode == 2) api.avformat_seek_file(self.context, @intCast(track), std.math.minInt(i64), timestamp, std.math.maxInt(i64), 0) else api.av_seek_frame(self.context, @intCast(track), timestamp, if (mode == 0) c.AVSEEK_FLAG_BACKWARD else 0);
    if (result < 0) return io_error;
    api.av_packet_unref(self.packet);
    self.valid_packet = false;
    return 0;
}
pub fn AMediaFormat_setInt32(format: ?*Format, key: [*:0]const u8, value: i32) callconv(.c) void {
    const self = format orelse return;
    self.put(std.mem.span(key), .{ .integer = value }) catch {};
}
pub fn AMediaCodec_createDecoderByType(kind: [*:0]const u8) callconv(.c) ?*anyopaque {
    std.debug.print("Media decoder unavailable: {s} (decoder backend not integrated)\n", .{kind});
    return null;
}
pub fn lookup(name: []const u8) ?usize {
    inline for (.{ "AMediaCodec_createDecoderByType", "AMediaFormat_setInt32", "AMediaFormat_new", "AMediaFormat_delete", "AMediaFormat_getInt32", "AMediaFormat_getInt64", "AMediaFormat_getFloat", "AMediaFormat_getString", "AMediaExtractor_new", "AMediaExtractor_delete", "AMediaExtractor_setDataSourceFd", "AMediaExtractor_setDataSource", "AMediaExtractor_getTrackCount", "AMediaExtractor_getTrackFormat", "AMediaExtractor_selectTrack", "AMediaExtractor_unselectTrack", "AMediaExtractor_getSampleTrackIndex", "AMediaExtractor_getSampleTime", "AMediaExtractor_getSampleSize", "AMediaExtractor_getSampleFlags", "AMediaExtractor_readSampleData", "AMediaExtractor_advance", "AMediaExtractor_seekTo" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(@This(), symbol));
    }
    return null;
}
