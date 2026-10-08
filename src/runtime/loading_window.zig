pub const Window = struct {
    generation: ?u32 = null,
    last_frame: u32 = 0,
    last_change: ?u32 = null,
    stable_frames: u32 = 30,

    pub fn observe(self: *Window, changing: bool, generation: u32, frame: u32) void {
        if (frame < self.last_frame) {
            self.generation = null;
            self.last_change = null;
        }
        const new_generation = if (self.generation) |previous| previous != generation else false;
        if (changing or new_generation) self.last_change = frame;
        self.generation = generation;
        self.last_frame = frame;
    }

    pub fn active(self: Window, frame: u32) bool {
        const changed = self.last_change orelse return false;
        return frame >= changed and frame - changed < self.stable_frames;
    }
};

const std = @import("std");

pub fn shouldCompact(changing: bool, available_kib: u64) bool {
    return changing and available_kib != 0 and available_kib < 160 * 1024;
}

test "loading compaction preserves headroom between synchronous asset restores" {
    try std.testing.expect(shouldCompact(true, 128 * 1024));
    try std.testing.expect(!shouldCompact(true, 160 * 1024));
    try std.testing.expect(!shouldCompact(true, 224 * 1024));
}

test "asset compaction does not interrupt active gameplay or unknown memory state" {
    try std.testing.expect(!shouldCompact(false, 64 * 1024));
    try std.testing.expect(!shouldCompact(true, 0));
}

test "loading budget covers UI initialization after scene completion" {
    var window: Window = .{};
    window.observe(false, 0, 600);
    try std.testing.expect(!window.active(600));
    window.observe(true, 1, 7482);
    window.observe(false, 1, 7488);
    try std.testing.expect(window.active(7488));
    try std.testing.expect(window.active(7495));
    try std.testing.expect(window.active(7511));
    try std.testing.expect(!window.active(7512));
}

test "a new scene restarts the loading budget" {
    var window: Window = .{};
    window.observe(true, 3, 100);
    window.observe(false, 3, 140);
    try std.testing.expect(!window.active(140));
    window.observe(false, 4, 141);
    try std.testing.expect(window.active(141));
    window.observe(true, 4, 170);
    try std.testing.expect(window.active(199));
    try std.testing.expect(!window.active(200));
}

test "a restarted frame counter clears an old loading window" {
    var window: Window = .{};
    window.observe(true, 8, 1000);
    window.observe(false, 8, 0);
    try std.testing.expect(!window.active(0));
    window.observe(true, 8, 6);
    try std.testing.expect(window.active(6));
}
