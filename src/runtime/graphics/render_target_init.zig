const std = @import("std");

// Android hands out zeroed GPU allocations; the firmware Mali driver can return stale memory.
// Unity's UI blur samples render-target texels it never writes, so zero each uninitialized
// 2D colour texture the first time it becomes a draw target.

const Enum = c_uint;
const Resolve = *const fn ([*:0]const u8) callconv(.c) ?*anyopaque;
const Storage = *const fn (Enum, c_int, Enum, c_int, c_int) callconv(.c) void;
const SubImage = *const fn (Enum, c_int, c_int, c_int, c_int, c_int, Enum, Enum, ?*const anyopaque) callconv(.c) void;
const CopySubImage = *const fn (Enum, c_int, c_int, c_int, c_int, c_int, c_int, c_int) callconv(.c) void;
const CopyImage = *const fn (c_uint, Enum, c_int, c_int, c_int, c_int, c_uint, Enum, c_int, c_int, c_int, c_int, c_int, c_int, c_int) callconv(.c) void;
const Attach = *const fn (Enum, Enum, Enum, c_uint, c_int) callconv(.c) void;
const Delete = *const fn (c_int, [*]const c_uint) callconv(.c) void;
const GetInteger = *const fn (Enum, *c_int) callconv(.c) void;
const GetBoolean = *const fn (Enum, [*]u8) callconv(.c) void;
const IsEnabled = *const fn (Enum) callconv(.c) u8;
const Toggle = *const fn (Enum) callconv(.c) void;
const ColorMask = *const fn (u8, u8, u8, u8) callconv(.c) void;
const ClearBuffer = *const fn (Enum, c_int, [*]const f32) callconv(.c) void;
const CheckStatus = *const fn (Enum) callconv(.c) Enum;

const texture_2d: Enum = 0x0DE1;
const texture_binding_2d: Enum = 0x8069;
const read_framebuffer: Enum = 0x8CA8;
const color_attachment0: Enum = 0x8CE0;
const framebuffer_complete: Enum = 0x8CD5;
const draw_buffer0: Enum = 0x8825;
const scissor_test: Enum = 0x0C11;
const rasterizer_discard: Enum = 0x8C89;
const color_writemask: Enum = 0x0C23;
const color: Enum = 0x1800;

var real_storage: ?Storage = null;
var real_sub_image: ?SubImage = null;
var real_copy_sub_image: ?CopySubImage = null;
var real_copy_image: ?CopyImage = null;
var real_attach: ?Attach = null;
var real_delete: ?Delete = null;
var gl: struct {
    get_integer: GetInteger,
    get_boolean: GetBoolean,
    is_enabled: IsEnabled,
    enable: Toggle,
    disable: Toggle,
    color_mask: ColorMask,
    clear_buffer: ClearBuffer,
    check_status: CheckStatus,
} = undefined;
var resolved = false;

var mutex: std.Thread.Mutex = .{};
var pending: std.AutoHashMapUnmanaged(c_uint, void) = .{};
var tracked = std.atomic.Value(usize).init(0);
var zeroed: u64 = 0;

fn clearable(internal: Enum) bool {
    return switch (internal) {
        0x8058,
        0x8C43,
        0x8051,
        0x8D62,
        0x8056,
        0x8057,
        0x8059, // RGBA8 SRGB8_A8 RGB8 RGB565 RGBA4 RGB5_A1 RGB10_A2
        0x8229,
        0x822B,
        0x822D,
        0x822F,
        0x881A,
        0x8C3A,
        0x822E,
        0x8230,
        0x8814, // R8 RG8 R16F RG16F RGBA16F R11G11B10F R32F RG32F RGBA32F
        => true,
        else => false,
    };
}

fn bound() c_uint {
    var value: c_int = 0;
    gl.get_integer(texture_binding_2d, &value);
    return @bitCast(value);
}

fn forget(name: c_uint) void {
    mutex.lock();
    defer mutex.unlock();
    if (pending.remove(name))
        tracked.store(pending.count(), .release);
}

fn any() bool {
    return tracked.load(.acquire) != 0;
}

fn texStorage2D(target: Enum, levels: c_int, internal: Enum, width: c_int, height: c_int) callconv(.c) void {
    real_storage.?(target, levels, internal, width, height);
    if (target != texture_2d or !clearable(internal))
        return;
    const name = bound();
    if (name == 0)
        return;
    mutex.lock();
    defer mutex.unlock();
    pending.put(std.heap.page_allocator, name, {}) catch return;
    tracked.store(pending.count(), .release);
}

fn texSubImage2D(target: Enum, level: c_int, x: c_int, y: c_int, width: c_int, height: c_int, format: Enum, kind: Enum, data: ?*const anyopaque) callconv(.c) void {
    if (target == texture_2d and any())
        forget(bound());
    real_sub_image.?(target, level, x, y, width, height, format, kind, data);
}

fn copyTexSubImage2D(target: Enum, level: c_int, x: c_int, y: c_int, source_x: c_int, source_y: c_int, width: c_int, height: c_int) callconv(.c) void {
    if (target == texture_2d and any())
        forget(bound());
    real_copy_sub_image.?(target, level, x, y, source_x, source_y, width, height);
}

fn copyImageSubData(source: c_uint, source_target: Enum, source_level: c_int, sx: c_int, sy: c_int, sz: c_int, destination: c_uint, destination_target: Enum, destination_level: c_int, dx: c_int, dy: c_int, dz: c_int, width: c_int, height: c_int, depth: c_int) callconv(.c) void {
    if (any())
        forget(destination);
    real_copy_image.?(source, source_target, source_level, sx, sy, sz, destination, destination_target, destination_level, dx, dy, dz, width, height, depth);
}

fn deleteTextures(count: c_int, names: [*]const c_uint) callconv(.c) void {
    if (any())
        for (names[0..@intCast(@max(count, 0))]) |name| forget(name);
    real_delete.?(count, names);
}

fn framebufferTexture2D(target: Enum, attachment: Enum, texture_target: Enum, texture: c_uint, level: c_int) callconv(.c) void {
    real_attach.?(target, attachment, texture_target, texture, level);
    if (target == read_framebuffer or attachment != color_attachment0 or texture_target != texture_2d or level != 0 or
        texture == 0 or !any())
        return;
    {
        mutex.lock();
        defer mutex.unlock();
        if (!pending.contains(texture))
            return;
    }
    var draw: c_int = 0;
    gl.get_integer(draw_buffer0, &draw);
    if (gl.check_status(target) != framebuffer_complete or draw != color_attachment0)
        return;
    const scissor = gl.is_enabled(scissor_test) != 0;
    const discard = gl.is_enabled(rasterizer_discard) != 0;
    var mask: [4]u8 = undefined;
    gl.get_boolean(color_writemask, &mask);
    const masked = !std.mem.eql(u8, &mask, &.{ 1, 1, 1, 1 });
    if (scissor) gl.disable(scissor_test);
    if (discard) gl.disable(rasterizer_discard);
    if (masked) gl.color_mask(1, 1, 1, 1);
    gl.clear_buffer(color, 0, &[_]f32{ 0, 0, 0, 0 });
    if (masked) gl.color_mask(mask[0], mask[1], mask[2], mask[3]);
    if (discard) gl.enable(rasterizer_discard);
    if (scissor) gl.enable(scissor_test);
    forget(texture);
    zeroed += 1;
    if (zeroed <= 3 or zeroed % 256 == 0)
        std.io.getStdErr().writer().print("Render target storage zeroed count={d}\n", .{zeroed}) catch {};
}

fn resolve_all(resolve: Resolve) bool {
    if (resolved) return true;
    inline for (.{
        .{ "get_integer", "glGetIntegerv" },    .{ "get_boolean", "glGetBooleanv" },
        .{ "is_enabled", "glIsEnabled" },       .{ "enable", "glEnable" },
        .{ "disable", "glDisable" },            .{ "color_mask", "glColorMask" },
        .{ "clear_buffer", "glClearBufferfv" }, .{ "check_status", "glCheckFramebufferStatus" },
    }) |entry| {
        @field(gl, entry[0]) = @ptrCast(@alignCast(resolve(entry[1]) orelse return false));
    }
    resolved = true;
    return true;
}

/// Wraps the GL entry points that allocate, fill, attach or delete 2D textures; null for others.
export fn dave_render_target_lookup(name: [*:0]const u8, real: ?*anyopaque, resolve: Resolve) ?*anyopaque {
    const address = real orelse return null;
    if (!resolve_all(resolve)) return null;
    const symbol = std.mem.span(name);
    if (std.mem.eql(u8, symbol, "glTexStorage2D")) {
        real_storage = @ptrCast(@alignCast(address));
        return @constCast(@as(*const anyopaque, &texStorage2D));
    } else if (std.mem.eql(u8, symbol, "glTexSubImage2D")) {
        real_sub_image = @ptrCast(@alignCast(address));
        return @constCast(@as(*const anyopaque, &texSubImage2D));
    } else if (std.mem.eql(u8, symbol, "glCopyTexSubImage2D")) {
        real_copy_sub_image = @ptrCast(@alignCast(address));
        return @constCast(@as(*const anyopaque, &copyTexSubImage2D));
    } else if (std.mem.eql(u8, symbol, "glCopyImageSubData")) {
        real_copy_image = @ptrCast(@alignCast(address));
        return @constCast(@as(*const anyopaque, &copyImageSubData));
    } else if (std.mem.eql(u8, symbol, "glFramebufferTexture2D")) {
        real_attach = @ptrCast(@alignCast(address));
        return @constCast(@as(*const anyopaque, &framebufferTexture2D));
    } else if (std.mem.eql(u8, symbol, "glDeleteTextures")) {
        real_delete = @ptrCast(@alignCast(address));
        return @constCast(@as(*const anyopaque, &deleteTextures));
    }
    return null;
}
