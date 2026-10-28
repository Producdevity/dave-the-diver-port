const std = @import("std");

pub const State = extern struct {
    scale: f32,
    percent: f32,
    applied_scale: f32,
    applied_percent: f32,
};
fn valid(scale: f32, percent: f32) bool {
    return std.math.isFinite(scale) and scale >= 0.01 and scale <= 1 and
        std.math.isFinite(percent) and percent >= 1 and percent <= 100;
}
pub export fn dave_world_scale_begin(state: *State, scale: f32, percent: f32) u8 {
    if (!valid(scale, percent)) return 0;
    state.* = .{ .scale = scale, .percent = percent, .applied_scale = scale, .applied_percent = percent };
    return 1;
}
pub export fn dave_world_scale_applied(state: *State, scale: f32, percent: f32) void {
    if (!valid(scale, percent)) return;
    state.applied_scale = scale;
    state.applied_percent = percent;
}
pub export fn dave_world_scale_observe(state: *State, scale: f32, percent: f32) u8 {
    if (!valid(scale, percent)) return 0;
    if (@abs(scale - state.applied_scale) > 0.00001) state.scale = scale;
    if (@abs(percent - state.applied_percent) > 0.001) state.percent = percent;
    return 1;
}
test "preset changes survive compositor staging and repeated restoration" {
    var state: State = undefined;
    try std.testing.expectEqual(@as(u8, 1), dave_world_scale_begin(&state, 0.6, 60));
    dave_world_scale_applied(&state, 1, 100);
    _ = dave_world_scale_observe(&state, 1, 100);
    try std.testing.expectEqual(@as(f32, 0.6), state.scale);
    for ([_]f32{ 0.8, 0.95, 0.6, 0.8 }) |scale| {
        dave_world_scale_applied(&state, state.scale, state.percent);
        _ = dave_world_scale_observe(&state, scale, scale * 100);
        try std.testing.expectEqual(scale, state.scale);
        try std.testing.expectEqual(scale * 100, state.percent);
        dave_world_scale_applied(&state, 1, 100);
        _ = dave_world_scale_observe(&state, 1, 100);
        try std.testing.expectEqual(scale, state.scale);
    }
}
test "independent game writes and invalid observations preserve valid preferences" {
    var state: State = undefined;
    _ = dave_world_scale_begin(&state, 0.6, 53);
    dave_world_scale_applied(&state, 1, 100);
    _ = dave_world_scale_observe(&state, 0.8, 100);
    try std.testing.expectEqual(@as(f32, 53), state.percent);
    _ = dave_world_scale_observe(&state, 0.8, 80);
    try std.testing.expectEqual(@as(f32, 80), state.percent);
    const saved = state;
    try std.testing.expectEqual(@as(u8, 0), dave_world_scale_observe(&state, std.math.nan(f32), 60));
    try std.testing.expectEqual(@as(u8, 0), dave_world_scale_begin(&state, 1.1, 60));
    try std.testing.expectEqualDeep(saved, state);
}
