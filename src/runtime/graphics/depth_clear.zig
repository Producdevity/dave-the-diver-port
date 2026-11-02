const std = @import("std");

// URP clears its 1024x1024 main-light shadow map every frame even when no caster draws into it.
// On the single-core Mali-G31 that depth-only clear and store costs 4-5 ms of GPU time per
// frame. When the texture still holds the result of the previous identical clear-only pass, the
// clear is withheld; it is replayed with its original state before any draw or other write that
// follows in the same pass. DAVE_DEPTH_CLEAR_ELISION=0 disables it.

const Enum = c_uint;
const Resolve = *const fn ([*:0]const u8) callconv(.c) ?*anyopaque;

const framebuffer: Enum = 0x8D40;
const draw_framebuffer: Enum = 0x8CA9;
const color_attachment0: Enum = 0x8CE0;
const depth_attachment: Enum = 0x8D00;
const stencil_attachment: Enum = 0x8D20;
const depth_stencil_attachment: Enum = 0x821A;
const object_type: Enum = 0x8CD0;
const object_name: Enum = 0x8CD1;
const none: c_int = 0;
const texture: c_int = 0x1702;
const depth_buffer_bit: c_uint = 0x100;
const stencil_buffer_bit: c_uint = 0x400;
const depth_writemask: Enum = 0x0B72;
const depth_clear_value: Enum = 0x0B73;
const scissor_test: Enum = 0x0C11;
const rasterizer_discard: Enum = 0x8C89;
const texture_2d: Enum = 0x0DE1;
const texture_binding_2d: Enum = 0x8069;
const depth: Enum = 0x1801;
const depth_stencil: Enum = 0x84F9;

pub const Gl = struct {
    get_attachment: *const fn (Enum, Enum, Enum, *c_int) callconv(.c) void,
    get_integer: *const fn (Enum, *c_int) callconv(.c) void,
    get_boolean: *const fn (Enum, *u8) callconv(.c) void,
    get_float: *const fn (Enum, *f32) callconv(.c) void,
    is_enabled: *const fn (Enum) callconv(.c) u8,
    enable: *const fn (Enum) callconv(.c) void,
    disable: *const fn (Enum) callconv(.c) void,
    depth_mask: *const fn (u8) callconv(.c) void,
    clear_depth: *const fn (f32) callconv(.c) void,
};

const Real = struct {
    bind_framebuffer: ?*const fn (Enum, c_uint) callconv(.c) void = null,
    clear: ?*const fn (c_uint) callconv(.c) void = null,
    draw_arrays: ?*const fn (Enum, c_int, c_int) callconv(.c) void = null,
    draw_elements: ?*const fn (Enum, c_int, Enum, ?*const anyopaque) callconv(.c) void = null,
    draw_arrays_instanced: ?*const fn (Enum, c_int, c_int, c_int) callconv(.c) void = null,
    draw_elements_instanced: ?*const fn (Enum, c_int, Enum, ?*const anyopaque, c_int) callconv(.c) void = null,
    draw_range_elements: ?*const fn (Enum, c_uint, c_uint, c_int, Enum, ?*const anyopaque) callconv(.c) void = null,
    clear_bufferfv: ?*const fn (Enum, c_int, [*]const f32) callconv(.c) void = null,
    clear_bufferiv: ?*const fn (Enum, c_int, [*]const c_int) callconv(.c) void = null,
    clear_bufferuiv: ?*const fn (Enum, c_int, [*]const c_uint) callconv(.c) void = null,
    clear_bufferfi: ?*const fn (Enum, c_int, f32, c_int) callconv(.c) void = null,
    blit_framebuffer: ?*const fn (c_int, c_int, c_int, c_int, c_int, c_int, c_int, c_int, c_uint, Enum) callconv(.c) void = null,
    invalidate_framebuffer: ?*const fn (Enum, c_int, [*]const Enum) callconv(.c) void = null,
    tex_image_2d: ?*const fn (Enum, c_int, c_int, c_int, c_int, c_int, Enum, Enum, ?*const anyopaque) callconv(.c) void = null,
    tex_storage_2d: ?*const fn (Enum, c_int, Enum, c_int, c_int) callconv(.c) void = null,
    delete_textures: ?*const fn (c_int, [*]const c_uint) callconv(.c) void = null,
};

var gl: Gl = undefined;
var real: Real = .{};
var resolved = false;

// Depth textures known to hold nothing but a full clear to `depth`. URP's shadow maps come from
// a render-texture pool and alternate between textures from frame to frame.
const Clean = struct { texture: c_uint = 0, depth: f32 = 0 };
var mutex: std.Thread.Mutex = .{};
var clean: [8]Clean = .{Clean{}} ** 8;
pub var elided: u64 = 0;

const Pass = struct {
    texture: c_uint = 0,
    pending: bool = false,
    cleared: bool = false,
    drawn: bool = false,
    depth: f32 = 0,
};
threadlocal var pass: Pass = .{};

fn attachment(point: Enum, field: Enum) c_int {
    var value: c_int = 0;
    gl.get_attachment(draw_framebuffer, point, field, &value);
    return value;
}

fn depthTexture() c_uint {
    if (attachment(depth_attachment, object_type) != texture) return 0;
    return @bitCast(attachment(depth_attachment, object_name));
}

fn find(name: c_uint) ?*Clean {
    if (name == 0) return null;
    for (&clean) |*entry| {
        if (entry.texture == name) return entry;
    }
    return null;
}

fn forget(name: c_uint) void {
    mutex.lock();
    defer mutex.unlock();
    if (find(name)) |entry| entry.* = .{};
}

fn remember(name: c_uint, value: f32) void {
    mutex.lock();
    defer mutex.unlock();
    const entry = find(name) orelse find_free: {
        for (&clean) |*slot| {
            if (slot.texture == 0) break :find_free slot;
        }
        break :find_free &clean[name % clean.len];
    };
    entry.* = .{ .texture = name, .depth = value };
}

fn watched(name: c_uint) bool {
    mutex.lock();
    defer mutex.unlock();
    return find(name) != null;
}

fn watching() bool {
    mutex.lock();
    defer mutex.unlock();
    for (clean) |entry| {
        if (entry.texture != 0) return true;
    }
    return false;
}

fn finish() void {
    if (pass.texture != 0 and pass.cleared and !pass.drawn) remember(pass.texture, pass.depth);
    pass = .{};
}

fn replay() void {
    var mask: u8 = 0;
    var previous: f32 = 0;
    gl.get_boolean(depth_writemask, &mask);
    gl.get_float(depth_clear_value, &previous);
    const scissor = gl.is_enabled(scissor_test) != 0;
    const discard = gl.is_enabled(rasterizer_discard) != 0;
    if (mask == 0) gl.depth_mask(1);
    if (scissor) gl.disable(scissor_test);
    if (discard) gl.disable(rasterizer_discard);
    if (previous != pass.depth) gl.clear_depth(pass.depth);
    real.clear.?(depth_buffer_bit);
    if (previous != pass.depth) gl.clear_depth(previous);
    if (discard) gl.enable(rasterizer_discard);
    if (scissor) gl.enable(scissor_test);
    if (mask == 0) gl.depth_mask(0);
    pass.pending = false;
    pass.cleared = true;
}

// Any write to the tracked texture: replay a withheld clear first, then it is no longer clean.
fn write() void {
    if (pass.texture == 0) return;
    if (pass.pending) replay();
    pass.drawn = true;
    forget(pass.texture);
}

fn bindFramebuffer(target: Enum, name: c_uint) callconv(.c) void {
    const draw = target == framebuffer or target == draw_framebuffer;
    if (draw) finish();
    real.bind_framebuffer.?(target, name);
    if (!draw or name == 0 or !watching()) return;
    const texture_name = depthTexture();
    if (watched(texture_name)) pass.texture = texture_name;
}

fn eligible(mask: c_uint) bool {
    if (mask & depth_buffer_bit == 0 or mask & ~(depth_buffer_bit | stencil_buffer_bit) != 0) return false;
    if (attachment(color_attachment0, object_type) != none) return false;
    if (mask & stencil_buffer_bit != 0 and attachment(stencil_attachment, object_type) != none) return false;
    var writes: u8 = 0;
    gl.get_boolean(depth_writemask, &writes);
    return writes != 0 and gl.is_enabled(scissor_test) == 0 and gl.is_enabled(rasterizer_discard) == 0;
}

fn clear(mask: c_uint) callconv(.c) void {
    var bound: c_int = 0;
    if (mask & depth_buffer_bit != 0) gl.get_integer(0x8CA6, &bound); // DRAW_FRAMEBUFFER_BINDING
    const target: c_uint = if (bound != 0) depthTexture() else 0;
    if (target == 0) return real.clear.?(mask);
    if (!eligible(mask)) {
        if (watched(target)) {
            pass.texture = target;
            write();
        }
        return real.clear.?(mask);
    }
    var value: f32 = 0;
    gl.get_float(depth_clear_value, &value);
    mutex.lock();
    const entry = find(target);
    const skip = enabled() and entry != null and entry.?.depth == value and !pass.drawn and !pass.cleared;
    if (!skip) if (entry) |e| {
        e.* = .{};
    };
    mutex.unlock();
    pass.texture = target;
    pass.depth = value;
    if (skip) {
        pass.pending = true;
        elided += 1;
        if (elided <= 3 or elided % 2048 == 0)
            std.io.getStdErr().writer().print("Depth clear elided count={d} texture={d}\n", .{ elided, target }) catch {};
        return;
    }
    // A full clear supersedes any withheld one.
    pass.pending = false;
    real.clear.?(mask);
    pass.cleared = true;
}

fn drawArrays(mode: Enum, first: c_int, count: c_int) callconv(.c) void {
    write();
    real.draw_arrays.?(mode, first, count);
}
fn drawElements(mode: Enum, count: c_int, kind: Enum, indices: ?*const anyopaque) callconv(.c) void {
    write();
    real.draw_elements.?(mode, count, kind, indices);
}
fn drawArraysInstanced(mode: Enum, first: c_int, count: c_int, instances: c_int) callconv(.c) void {
    write();
    real.draw_arrays_instanced.?(mode, first, count, instances);
}
fn drawElementsInstanced(mode: Enum, count: c_int, kind: Enum, indices: ?*const anyopaque, instances: c_int) callconv(.c) void {
    write();
    real.draw_elements_instanced.?(mode, count, kind, indices, instances);
}
fn drawRangeElements(mode: Enum, start: c_uint, end: c_uint, count: c_int, kind: Enum, indices: ?*const anyopaque) callconv(.c) void {
    write();
    real.draw_range_elements.?(mode, start, end, count, kind, indices);
}
fn clearBufferfv(buffer: Enum, index: c_int, value: [*]const f32) callconv(.c) void {
    if (buffer == depth or buffer == depth_stencil) write();
    real.clear_bufferfv.?(buffer, index, value);
}
fn clearBufferiv(buffer: Enum, index: c_int, value: [*]const c_int) callconv(.c) void {
    if (buffer == depth or buffer == depth_stencil) write();
    real.clear_bufferiv.?(buffer, index, value);
}
fn clearBufferuiv(buffer: Enum, index: c_int, value: [*]const c_uint) callconv(.c) void {
    real.clear_bufferuiv.?(buffer, index, value);
}
fn clearBufferfi(buffer: Enum, index: c_int, value: f32, stencil: c_int) callconv(.c) void {
    write();
    real.clear_bufferfi.?(buffer, index, value, stencil);
}
fn blitFramebuffer(sx0: c_int, sy0: c_int, sx1: c_int, sy1: c_int, dx0: c_int, dy0: c_int, dx1: c_int, dy1: c_int, mask: c_uint, filter: Enum) callconv(.c) void {
    write();
    real.blit_framebuffer.?(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, mask, filter);
}

// Invalidation only permits the driver to drop contents, so a clean texture keeps them: its depth
// entry is dropped from the list and any other attachments are still invalidated.
fn invalidateFramebuffer(target: Enum, count: c_int, attachments: [*]const Enum) callconv(.c) void {
    const list = attachments[0..@intCast(@max(count, 0))];
    if (target == 0x8CA8) {
        if (watching()) {
            mutex.lock();
            clean = .{Clean{}} ** 8;
            mutex.unlock();
        }
    } else if (pass.texture != 0) {
        var kept: [16]Enum = undefined;
        var n: usize = 0;
        for (list) |point| {
            if (point == depth_attachment or point == depth_stencil_attachment or n == kept.len) continue;
            kept[n] = point;
            n += 1;
        }
        if (n != list.len and n < kept.len) {
            if (!pass.drawn and watched(pass.texture)) {
                if (n != 0) real.invalidate_framebuffer.?(target, @intCast(n), &kept);
                return;
            }
            write();
        }
    }
    real.invalidate_framebuffer.?(target, count, attachments);
}

fn boundTexture() c_uint {
    var value: c_int = 0;
    gl.get_integer(texture_binding_2d, &value);
    return @bitCast(value);
}

fn texImage2D(target: Enum, level: c_int, internal: c_int, width: c_int, height: c_int, border: c_int, format: Enum, kind: Enum, data: ?*const anyopaque) callconv(.c) void {
    if (target == texture_2d and watching()) forget(boundTexture());
    real.tex_image_2d.?(target, level, internal, width, height, border, format, kind, data);
}
fn texStorage2D(target: Enum, levels: c_int, internal: Enum, width: c_int, height: c_int) callconv(.c) void {
    if (target == texture_2d and watching()) forget(boundTexture());
    real.tex_storage_2d.?(target, levels, internal, width, height);
}
fn deleteTextures(count: c_int, names: [*]const c_uint) callconv(.c) void {
    if (watching()) for (names[0..@intCast(@max(count, 0))]) |name| forget(name);
    real.delete_textures.?(count, names);
}

var enabled_state: ?bool = null;
fn enabled() bool {
    if (enabled_state == null) {
        const value = std.posix.getenv("DAVE_DEPTH_CLEAR_ELISION");
        enabled_state = !(value != null and std.mem.eql(u8, value.?, "0"));
    }
    return enabled_state.?;
}

fn resolveAll(resolve: Resolve) bool {
    if (resolved) return true;
    inline for (.{
        .{ "get_attachment", "glGetFramebufferAttachmentParameteriv" }, .{ "get_integer", "glGetIntegerv" },
        .{ "get_boolean", "glGetBooleanv" },                            .{ "get_float", "glGetFloatv" },
        .{ "is_enabled", "glIsEnabled" },                               .{ "enable", "glEnable" },
        .{ "disable", "glDisable" },                                    .{ "depth_mask", "glDepthMask" },
        .{ "clear_depth", "glClearDepthf" },
    }) |entry| {
        @field(gl, entry[0]) = @ptrCast(@alignCast(resolve(entry[1]) orelse return false));
    }
    resolved = true;
    return true;
}

const wrappers = .{
    .{ "glBindFramebuffer", "bind_framebuffer", &bindFramebuffer },
    .{ "glClear", "clear", &clear },
    .{ "glDrawArrays", "draw_arrays", &drawArrays },
    .{ "glDrawElements", "draw_elements", &drawElements },
    .{ "glDrawArraysInstanced", "draw_arrays_instanced", &drawArraysInstanced },
    .{ "glDrawElementsInstanced", "draw_elements_instanced", &drawElementsInstanced },
    .{ "glDrawRangeElements", "draw_range_elements", &drawRangeElements },
    .{ "glClearBufferfv", "clear_bufferfv", &clearBufferfv },
    .{ "glClearBufferiv", "clear_bufferiv", &clearBufferiv },
    .{ "glClearBufferuiv", "clear_bufferuiv", &clearBufferuiv },
    .{ "glClearBufferfi", "clear_bufferfi", &clearBufferfi },
    .{ "glBlitFramebuffer", "blit_framebuffer", &blitFramebuffer },
    .{ "glInvalidateFramebuffer", "invalidate_framebuffer", &invalidateFramebuffer },
    .{ "glTexImage2D", "tex_image_2d", &texImage2D },
    .{ "glTexStorage2D", "tex_storage_2d", &texStorage2D },
    .{ "glDeleteTextures", "delete_textures", &deleteTextures },
};

/// Wraps the GL entry points that bind, clear, draw into or respecify depth targets; null for others.
export fn dave_depth_clear_lookup(name: [*:0]const u8, address: ?*anyopaque, resolve: Resolve) ?*anyopaque {
    const function = address orelse return null;
    const symbol = std.mem.span(name);
    inline for (wrappers) |entry| {
        if (std.mem.eql(u8, symbol, entry[0])) {
            if (!resolveAll(resolve)) return null;
            @field(real, entry[1]) = @ptrCast(@alignCast(function));
            return @constCast(@as(*const anyopaque, entry[2]));
        }
    }
    return null;
}

const Fake = struct {
    const Fbo = struct { color: c_int = none, depth_type: c_int = none, depth_name: c_int = 0 };
    var fbos: [8]Fbo = .{Fbo{}} ** 8;
    var bound: c_uint = 0;
    var mask: u8 = 1;
    var scissor: u8 = 0;
    var discard: u8 = 0;
    var clear_value: f32 = 1;
    var texture_binding: c_int = 0;
    var clears: std.ArrayListUnmanaged(struct { fbo: c_uint, value: f32, mask: u8, scissor: u8 }) = .{};
    var draws: u32 = 0;

    fn reset() void {
        fbos = .{Fbo{}} ** 8;
        bound = 0;
        mask = 1;
        scissor = 0;
        discard = 0;
        clear_value = 1;
        clears = .{};
        draws = 0;
        clean = .{Clean{}} ** 8;
        pass = .{};
        elided = 0;
        enabled_state = true;
        gl = .{ .get_attachment = getAttachment, .get_integer = getInteger, .get_boolean = getBoolean, .get_float = getFloat, .is_enabled = isEnabled, .enable = enable, .disable = disable, .depth_mask = depthMask, .clear_depth = clearDepth };
        real.bind_framebuffer = bind;
        real.clear = doClear;
        real.draw_arrays = drawArraysFake;
        real.delete_textures = deleteFake;
        real.invalidate_framebuffer = invalidateFake;
        real.tex_image_2d = texImageFake;
    }
    fn getAttachment(target: Enum, point: Enum, field: Enum, value: *c_int) callconv(.c) void {
        _ = target;
        const f = fbos[bound];
        value.* = switch (point) {
            color_attachment0 => if (field == object_type) f.color else 1,
            depth_attachment => if (field == object_type) f.depth_type else f.depth_name,
            else => none,
        };
    }
    fn getInteger(name: Enum, value: *c_int) callconv(.c) void {
        value.* = if (name == texture_binding_2d) texture_binding else @intCast(bound);
    }
    fn getBoolean(_: Enum, value: *u8) callconv(.c) void {
        value.* = mask;
    }
    fn getFloat(_: Enum, value: *f32) callconv(.c) void {
        value.* = clear_value;
    }
    fn isEnabled(cap: Enum) callconv(.c) u8 {
        return if (cap == scissor_test) scissor else discard;
    }
    fn enable(cap: Enum) callconv(.c) void {
        if (cap == scissor_test) scissor = 1 else discard = 1;
    }
    fn disable(cap: Enum) callconv(.c) void {
        if (cap == scissor_test) scissor = 0 else discard = 0;
    }
    fn depthMask(value: u8) callconv(.c) void {
        mask = value;
    }
    fn clearDepth(value: f32) callconv(.c) void {
        clear_value = value;
    }
    fn bind(_: Enum, name: c_uint) callconv(.c) void {
        bound = name;
    }
    fn doClear(_: c_uint) callconv(.c) void {
        clears.append(std.testing.allocator, .{ .fbo = bound, .value = clear_value, .mask = mask, .scissor = scissor }) catch unreachable;
    }
    fn drawArraysFake(_: Enum, _: c_int, _: c_int) callconv(.c) void {
        draws += 1;
    }
    fn deleteFake(_: c_int, _: [*]const c_uint) callconv(.c) void {}
    fn invalidateFake(_: Enum, _: c_int, _: [*]const Enum) callconv(.c) void {}
    fn texImageFake(_: Enum, _: c_int, _: c_int, _: c_int, _: c_int, _: c_int, _: Enum, _: Enum, _: ?*const anyopaque) callconv(.c) void {}

    // A shadow pass on fbo 3 (depth texture 7) followed by the scene on fbo 5 (colour + depth 9).
    fn frame(casters: u32) void {
        bindFramebuffer(framebuffer, 3);
        clear(depth_buffer_bit);
        for (0..casters) |_| drawArrays(4, 0, 3);
        bindFramebuffer(framebuffer, 5);
        clear(depth_buffer_bit | 0x4000);
        drawArrays(4, 0, 3);
    }
};

fn setupShadowScene() void {
    Fake.reset();
    Fake.fbos[3] = .{ .depth_type = texture, .depth_name = 7 };
    Fake.fbos[5] = .{ .color = texture, .depth_type = texture, .depth_name = 9 };
}

test "a repeated clear-only shadow pass is elided and the texture stays clean" {
    setupShadowScene();
    defer Fake.clears.deinit(std.testing.allocator);
    Fake.frame(0);
    try std.testing.expectEqual(@as(usize, 2), Fake.clears.items.len);
    try std.testing.expect(watched(7));
    Fake.frame(0);
    Fake.frame(0);
    try std.testing.expectEqual(@as(u64, 2), elided);
    // Only the scene clears reach the driver after the first frame.
    try std.testing.expectEqual(@as(usize, 4), Fake.clears.items.len);
    for (Fake.clears.items[2..]) |c| try std.testing.expectEqual(@as(c_uint, 5), c.fbo);
}

test "a withheld clear is replayed with its original state before the first caster draw" {
    setupShadowScene();
    defer Fake.clears.deinit(std.testing.allocator);
    Fake.frame(0);
    bindFramebuffer(framebuffer, 3);
    clear(depth_buffer_bit);
    Fake.mask = 0;
    Fake.scissor = 1;
    Fake.clear_value = 0.25;
    drawArrays(4, 0, 3);
    const replayed = Fake.clears.items[Fake.clears.items.len - 1];
    try std.testing.expectEqual(@as(c_uint, 3), replayed.fbo);
    try std.testing.expectEqual(@as(f32, 1), replayed.value);
    try std.testing.expectEqual(@as(u8, 1), replayed.mask);
    try std.testing.expectEqual(@as(u8, 0), replayed.scissor);
    try std.testing.expectEqual(@as(u8, 0), Fake.mask);
    try std.testing.expectEqual(@as(u8, 1), Fake.scissor);
    try std.testing.expectEqual(@as(f32, 0.25), Fake.clear_value);
    try std.testing.expectEqual(@as(u32, 2), Fake.draws);
    try std.testing.expect(!watched(7));
    Fake.clear_value = 1;
    Fake.mask = 1;
    Fake.scissor = 0;
    // After a caster frame the next clear must reach the driver again.
    const before = Fake.clears.items.len;
    bindFramebuffer(framebuffer, 5);
    bindFramebuffer(framebuffer, 3);
    clear(depth_buffer_bit);
    try std.testing.expectEqual(before + 1, Fake.clears.items.len);
}

test "different clear values, scissored clears and colour targets are never elided" {
    setupShadowScene();
    defer Fake.clears.deinit(std.testing.allocator);
    Fake.frame(0);
    Fake.clear_value = 0.5;
    Fake.frame(0);
    try std.testing.expectEqual(@as(u64, 0), elided);
    Fake.clear_value = 1;
    Fake.frame(0);
    Fake.scissor = 1;
    Fake.frame(0);
    try std.testing.expectEqual(@as(u64, 0), elided);
    Fake.scissor = 0;
    Fake.fbos[3].color = texture;
    Fake.frame(0);
    Fake.frame(0);
    try std.testing.expectEqual(@as(u64, 0), elided);
}

test "deleting or respecifying the texture and draws through another framebuffer forget it" {
    setupShadowScene();
    defer Fake.clears.deinit(std.testing.allocator);
    Fake.frame(0);
    deleteTextures(1, &[_]c_uint{7});
    try std.testing.expect(!watched(7));
    Fake.frame(0);
    Fake.texture_binding = 7;
    texImage2D(texture_2d, 0, 0, 1, 1, 0, 0, 0, null);
    try std.testing.expect(!watched(7));
    Fake.frame(0);
    Fake.fbos[4] = .{ .color = texture, .depth_type = texture, .depth_name = 7 };
    bindFramebuffer(framebuffer, 4);
    drawArrays(4, 0, 3);
    try std.testing.expect(!watched(7));
    Fake.frame(0);
    invalidateFramebuffer(0x8CA8, 1, &[_]Enum{depth_attachment});
    try std.testing.expect(!watched(7));
}

test "invalidating colour and depth before the clear keeps a clean depth texture" {
    setupShadowScene();
    defer Fake.clears.deinit(std.testing.allocator);
    Fake.frame(0);
    bindFramebuffer(framebuffer, 3);
    invalidateFramebuffer(framebuffer, 2, &[_]Enum{ color_attachment0, depth_attachment });
    clear(depth_buffer_bit);
    bindFramebuffer(framebuffer, 5);
    try std.testing.expectEqual(@as(u64, 1), elided);
    try std.testing.expect(watched(7));
}

test "the environment switch keeps every clear" {
    setupShadowScene();
    defer Fake.clears.deinit(std.testing.allocator);
    enabled_state = false;
    Fake.frame(0);
    Fake.frame(0);
    try std.testing.expectEqual(@as(u64, 0), elided);
    try std.testing.expectEqual(@as(usize, 4), Fake.clears.items.len);
}

test "shadow maps alternating between pooled textures are both elided" {
    setupShadowScene();
    defer Fake.clears.deinit(std.testing.allocator);
    Fake.fbos[6] = .{ .depth_type = texture, .depth_name = 8 };
    for (0..6) |round| {
        bindFramebuffer(framebuffer, if (round % 2 == 0) 3 else 6);
        clear(depth_buffer_bit);
        bindFramebuffer(framebuffer, 5);
        clear(depth_buffer_bit | 0x4000);
        drawArrays(4, 0, 3);
    }
    try std.testing.expectEqual(@as(u64, 4), elided);
    try std.testing.expect(watched(7) and watched(8));
}
