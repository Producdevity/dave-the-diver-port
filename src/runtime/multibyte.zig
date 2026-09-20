const std = @import("std");
const c = @cImport({
    @cInclude("errno.h");
});

pub const State = extern struct {
    sequence: [4]u8 = @splat(0),
    reserved: [4]u8 = @splat(0),
};
pub const illegal = std.math.maxInt(usize);
pub const incomplete = illegal - 1;
threadlocal var decode_state: State = .{};
threadlocal var length_state: State = .{};
threadlocal var encode_state: State = .{};
threadlocal var legacy_state: State = .{};

comptime {
    if (@import("builtin").cpu.arch != .aarch64 or @import("builtin").os.tag != .linux)
        @compileError("Android multibyte ABI requires Linux AArch64");
    std.debug.assert(@sizeOf(State) == 8 and @alignOf(State) == 1);
}

fn reset(state: *State) void {
    state.sequence = @splat(0);
}
fn fail(state: *State, code: c_int) usize {
    reset(state);
    std.c._errno().* = code;
    return illegal;
}
fn initial(state: *const State) bool {
    return std.mem.allEqual(u8, &state.sequence, 0);
}

// State protocol and conversion rules follow AOSP mbrtoc32/c32rtomb (LICENSE).
pub export fn bionic_mbrtowc(output: ?*u32, input: ?[*]const u8, size: usize, supplied: ?*State) usize {
    const state = supplied orelse &decode_state;
    if (state.sequence[3] != 0) return fail(state, c.EINVAL);
    const bytes = input orelse "";
    const count = if (input == null) 1 else size;
    const target = if (input == null) null else output;
    if (count == 0) return incomplete;
    if (initial(state) and bytes[0] < 0x80) {
        if (target) |p| p.* = bytes[0];
        return if (bytes[0] == 0) 0 else 1;
    }
    const have: usize = if (state.sequence[2] != 0) 3 else if (state.sequence[1] != 0) 2 else if (state.sequence[0] != 0) 1 else 0;
    const first = if (have == 0) bytes[0] else state.sequence[0];
    const length: usize = if (first & 0xe0 == 0xc0) 2 else if (first & 0xf0 == 0xe0) 3 else if (first & 0xf8 == 0xf0) 4 else return fail(state, c.EILSEQ);
    if (have >= length) return fail(state, c.EINVAL);
    const wanted = length - have;
    for (0..@min(wanted, count)) |i| {
        if (have + i != 0 and bytes[i] & 0xc0 != 0x80) return fail(state, c.EILSEQ);
        state.sequence[have + i] = bytes[i];
    }
    if (count < wanted) return incomplete;
    const scalar = std.unicode.utf8Decode(state.sequence[0..length]) catch return fail(state, c.EILSEQ);
    if (target) |p| p.* = scalar;
    reset(state);
    return wanted;
}

pub export fn bionic_mbrlen(input: ?[*]const u8, size: usize, supplied: ?*State) usize {
    return bionic_mbrtowc(null, input, size, supplied orelse &length_state);
}

pub export fn bionic_mbtowc(output: ?*u32, input: ?[*]const u8, size: usize) c_int {
    if (input == null) {
        reset(&legacy_state);
        return 0;
    }
    const result = bionic_mbrtowc(output, input, size, &legacy_state);
    if (result == incomplete) std.c._errno().* = c.EILSEQ;
    if (result == illegal or result == incomplete) return -1;
    return @intCast(result);
}

pub export fn bionic_wcrtomb(output: ?[*]u8, scalar: u32, supplied: ?*State) usize {
    const state = supplied orelse &encode_state;
    if (output == null or scalar == 0) {
        if (output) |bytes| bytes[0] = 0;
        reset(state);
        return 1;
    }
    if (!initial(state)) return fail(state, c.EILSEQ);
    const bytes = output.?;
    if (scalar < 0x80) {
        bytes[0] = @intCast(scalar);
        return 1;
    }
    // Bionic encodes all 21-bit values, including surrogate values; its decoder
    // rejects non-Unicode sequences. Do not substitute glibc's 5/6-byte encoding.
    const length: usize = if (scalar <= 0x7ff) 2 else if (scalar <= 0xffff) 3 else if (scalar <= 0x1fffff) 4 else return fail(state, c.EILSEQ);
    const lead: u8 = switch (length) {
        2 => 0xc0,
        3 => 0xe0,
        else => 0xf0,
    };
    var value = scalar;
    var i = length - 1;
    while (i > 0) : (i -= 1) {
        bytes[i] = @as(u8, @intCast(value & 0x3f)) | 0x80;
        value >>= 6;
    }
    bytes[0] = @as(u8, @intCast(value)) | lead;
    return length;
}

pub export fn bionic_mbsinit(state: ?*const State) c_int {
    return @intFromBool(state == null or initial(state.?));
}

pub fn lookup(name: []const u8) ?usize {
    inline for (.{ "mbrtowc", "mbrlen", "mbtowc", "wcrtomb", "mbsinit" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(@This(), "bionic_" ++ symbol));
    }
    return null;
}
