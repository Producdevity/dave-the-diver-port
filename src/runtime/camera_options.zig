const std = @import("std");

pub const Options = extern struct {
    component: ?*anyopaque,
    camera_id: i32,
    post_processing: u8,
    shadows: u8,
};

pub const State = extern struct {
    cameras: [64]Options = undefined,
    count: usize = 0,
};

pub export fn dave_camera_options_record(state: *State, component: ?*anyopaque, camera_id: i32, post_processing: u8, shadows: u8) i32 {
    if (state.count > state.cameras.len or component == null or camera_id == 0 or post_processing > 1 or shadows > 1) return -1;
    for (state.cameras[0..state.count]) |saved| {
        if (saved.camera_id == camera_id) return if (saved.component == component) 0 else -1;
    }
    if (state.count == state.cameras.len) return -1;
    state.cameras[state.count] = .{ .component = component, .camera_id = camera_id, .post_processing = post_processing, .shadows = shadows };
    state.count += 1;
    return 1;
}

pub export fn dave_camera_options_restore(state: *State, context: ?*anyopaque, restore: *const fn (?*anyopaque, *const Options) callconv(.c) c_int) usize {
    if (state.count > state.cameras.len) return 0;
    var restored: usize = 0;
    for (state.cameras[0..state.count]) |*saved| {
        restored += @intFromBool(restore(context, saved) != 0);
    }
    state.count = 0;
    return restored;
}

test "repeated quality changes retain the original camera settings" {
    var state: State = .{};
    var camera: u8 = 0;
    try std.testing.expectEqual(@as(i32, 1), dave_camera_options_record(&state, &camera, -32, 1, 1));
    try std.testing.expectEqual(@as(i32, 0), dave_camera_options_record(&state, &camera, -32, 0, 0));
    try std.testing.expectEqual(@as(usize, 1), state.count);
    try std.testing.expectEqual(@as(u8, 1), state.cameras[0].post_processing);
    try std.testing.expectEqual(@as(u8, 1), state.cameras[0].shadows);
}

test "camera identity reuse and invalid options leave the snapshot unchanged" {
    var state: State = .{};
    var cameras: [2]u8 = .{ 0, 0 };
    try std.testing.expectEqual(@as(i32, 1), dave_camera_options_record(&state, &cameras[0], 12, 0, 1));
    try std.testing.expectEqual(@as(i32, -1), dave_camera_options_record(&state, &cameras[1], 12, 1, 0));
    try std.testing.expectEqual(@as(i32, -1), dave_camera_options_record(&state, null, 13, 1, 0));
    try std.testing.expectEqual(@as(i32, -1), dave_camera_options_record(&state, &cameras[1], 0, 1, 0));
    try std.testing.expectEqual(@as(i32, -1), dave_camera_options_record(&state, &cameras[1], 13, 2, 0));
    try std.testing.expectEqual(@as(usize, 1), state.count);
}

test "restore skips destroyed cameras and clears the completed lifecycle" {
    const Context = struct {
        camera: u8 = 0,
        calls: usize = 0,
        post_processing: u8 = 0,
        shadows: u8 = 0,

        fn restore(raw: ?*anyopaque, saved: *const Options) callconv(.c) c_int {
            const self: *@This() = @ptrCast(@alignCast(raw.?));
            self.calls += 1;
            if (saved.component != @as(?*anyopaque, &self.camera) or saved.camera_id != 12) return 0;
            self.post_processing = saved.post_processing;
            self.shadows = saved.shadows;
            return 1;
        }
    };
    var state: State = .{};
    var context: Context = .{};
    var destroyed: u8 = 0;
    _ = dave_camera_options_record(&state, &context.camera, 12, 1, 1);
    _ = dave_camera_options_record(&state, &destroyed, 13, 1, 0);
    try std.testing.expectEqual(@as(usize, 1), dave_camera_options_restore(&state, &context, Context.restore));
    try std.testing.expectEqual(@as(usize, 2), context.calls);
    try std.testing.expectEqual(@as(u8, 1), context.post_processing);
    try std.testing.expectEqual(@as(u8, 1), context.shadows);
    try std.testing.expectEqual(@as(usize, 0), state.count);
    try std.testing.expectEqual(@as(usize, 0), dave_camera_options_restore(&state, &context, Context.restore));
}

test "snapshot capacity rejects overflow without losing restoration data" {
    var state: State = .{};
    var cameras: [65]u8 = @splat(0);
    for (cameras[0..64], 0..) |*camera, index| {
        try std.testing.expectEqual(@as(i32, 1), dave_camera_options_record(&state, camera, @intCast(index + 1), 1, 0));
    }
    try std.testing.expectEqual(@as(i32, -1), dave_camera_options_record(&state, &cameras[64], 65, 1, 0));
    try std.testing.expectEqual(@as(usize, 64), state.count);
    for (state.cameras, 0..) |saved, index| {
        try std.testing.expectEqual(@as(i32, @intCast(index + 1)), saved.camera_id);
    }
}
