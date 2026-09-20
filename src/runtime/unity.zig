const std = @import("std");

pub const Resolve = *const fn ([*:0]const u8) callconv(.c) ?*const anyopaque;
pub const Register = *const fn ([*:0]const u8, *const anyopaque) callconv(.c) void;
const SetBuffer = *const fn (c_int) callconv(.c) void;
const upload_buffer_call = "UnityEngine.QualitySettings::set_asyncUploadBufferSize(System.Int32)";
var set_buffer: ?SetBuffer = null;

// Unity caches internal calls, so install before game scripts initialize.
pub export fn unity_configure_uploads(resolve: Resolve, register: Register) bool {
    if (set_buffer != null) return true;
    const address = resolve(upload_buffer_call) orelse return false;
    set_buffer = @ptrCast(@alignCast(address));
    register(upload_buffer_call, @ptrCast(&limitUploadBuffer));
    limitUploadBuffer(4);
    return true;
}

fn limitUploadBuffer(megabytes: c_int) callconv(.c) void {
    set_buffer.?(@min(megabytes, 4));
}

const Fixture = struct {
    var value: c_int = 0;
    var binding: ?SetBuffer = null;
    var registrations: usize = 0;

    fn resolve(name: [*:0]const u8) callconv(.c) ?*const anyopaque {
        if (!std.mem.eql(u8, std.mem.span(name), upload_buffer_call)) return null;
        return @ptrCast(&set);
    }
    fn missing(_: [*:0]const u8) callconv(.c) ?*const anyopaque {
        return null;
    }
    fn register(name: [*:0]const u8, address: *const anyopaque) callconv(.c) void {
        std.debug.assert(std.mem.eql(u8, std.mem.span(name), upload_buffer_call));
        binding = @ptrCast(@alignCast(address));
        registrations += 1;
    }
    fn set(size: c_int) callconv(.c) void {
        value = size;
    }
    fn reset() void {
        set_buffer = null;
        value = 0;
        binding = null;
        registrations = 0;
    }
};

test "registers a persistent cap and preserves smaller requests" {
    Fixture.reset();
    defer Fixture.reset();
    try std.testing.expect(unity_configure_uploads(Fixture.resolve, Fixture.register));
    try std.testing.expectEqual(@as(c_int, 4), Fixture.value);
    Fixture.binding.?(32);
    try std.testing.expectEqual(@as(c_int, 4), Fixture.value);
    Fixture.binding.?(2);
    try std.testing.expectEqual(@as(c_int, 2), Fixture.value);
    try std.testing.expect(unity_configure_uploads(Fixture.resolve, Fixture.register));
    try std.testing.expectEqual(@as(usize, 1), Fixture.registrations);
}

test "missing Unity call leaves registration untouched and allows retry" {
    Fixture.reset();
    defer Fixture.reset();
    try std.testing.expect(!unity_configure_uploads(Fixture.missing, Fixture.register));
    try std.testing.expectEqual(@as(usize, 0), Fixture.registrations);
    try std.testing.expect(unity_configure_uploads(Fixture.resolve, Fixture.register));
}
