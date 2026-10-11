const std = @import("std");
const bundle = @import("bundle.zig");
const audio = @import("audio.zig");
const type_trees = @import("type_trees.zig");
const layout = @import("layout.zig");

pub fn prepare(directory: std.fs.Dir) !void {
    try @import("boot.zig").prepare(directory);
    try @import("native.zig").prepare(directory);
    try patch(directory, "assets/bin/Data/data.unity3d", core_hash, &core_changes, false);
    try prepareFonts(directory);
    const shaders = @import("shaders.zig");
    try shaders.prepare(directory);
    const phone = @import("phone.zig");
    try phone.prepare(directory);
    const fish = @import("fish.zig");
    try fish.prepare(directory);
    const mobile_ui = @import("mobile_ui.zig");
    try mobile_ui.prepare(directory);
    const max_changes = comptime count: {
        var largest: usize = 0;
        for (audio.banks) |bank| largest = @max(largest, bank.offsets.len);
        break :count largest;
    };
    var changes: [max_changes]bundle.Change = undefined;
    for (audio.banks) |bank| {
        if (std.mem.eql(u8, bank.name, layout.equipment_name)) continue;
        var path_buffer: [128]u8 = undefined;
        const path = try std.fmt.bufPrint(&path_buffer, "assets/aa/Android/{s}", .{bank.name});
        var hash: [32]u8 = undefined;
        _ = try std.fmt.hexToBytes(&hash, bank.hash);
        for (bank.offsets, changes[0..bank.offsets.len]) |offset, *change|
            change.* = .{ .offset = offset, .before = "\x00", .after = "\x01" };
        try patch(directory, path, hash, changes[0..bank.offsets.len], false);
    }
    for (type_trees.bundles) |entry| {
        if (std.mem.eql(u8, entry.name, phone.bundle_name) or fish.contains(entry.name) or shaders.contains(entry.name) or std.mem.eql(u8, entry.name, mobile_ui.name)) continue;
        var path_buffer: [128]u8 = undefined;
        const path = try std.fmt.bufPrint(&path_buffer, "assets/aa/Android/{s}", .{entry.name});
        var hash: [32]u8 = undefined;
        _ = try std.fmt.hexToBytes(&hash, entry.hash);
        const changes_for_bundle = strippedLayout(entry.name);
        try patch(directory, path, hash, changes_for_bundle, true);
    }
    try @import("title.zig").prepare(directory);
    try @import("effects.zig").prepare(directory);
    try patch(directory, "assets/aa/Android/" ++ layout.results_name, layout.results_hash, &layout.results_changes, false);
    try patch(directory, "assets/aa/Android/" ++ layout.hud_name, layout.hud_hash, &layout.hud_changes, false);
    try patch(directory, "assets/aa/Android/" ++ layout.inventory_name, layout.inventory_hash, &layout.inventory_changes, false);
    try @import("pause.zig").prepare(directory);
    try patch(directory, "assets/aa/Android/" ++ layout.restaurant_menu_name, layout.restaurant_menu_hash, &layout.restaurant_menu_changes, false);
    try patch(directory, "assets/aa/Android/" ++ layout.equipment_name, layout.equipment_hash, &layout.equipment_changes, true);
    try prepareSceneLayouts(directory);
    try @import("scene.zig").prepare(directory);
    try @import("static_coral.zig").prepare(directory);
    try @import("terrain.zig").prepare(directory);
    try @import("portrait.zig").prepare(directory);
    // Unity resolves loose resources against the active data pack after startup.
    const resources = [_][]const u8{ "Resources/unity default resources", "resources.resource", "sharedassets0.resource" };
    try directory.makePath("UnityDataAssetPack/assets/bin/Data/Resources");
    for (resources) |name| {
        var from_buffer: [128]u8 = undefined;
        var to_buffer: [128]u8 = undefined;
        const from = try std.fmt.bufPrint(&from_buffer, "assets/bin/Data/{s}", .{name});
        const to = try std.fmt.bufPrint(&to_buffer, "UnityDataAssetPack/assets/bin/Data/{s}", .{name});
        try directory.copyFile(from, directory, to, .{});
    }
}

pub fn prepareSceneLayouts(directory: std.fs.Dir) !void {
    for (layout.scene_banks) |bank| {
        var buffer: [128]u8 = undefined;
        const path = try std.fmt.bufPrint(&buffer, "assets/aa/Android/{s}", .{bank.name});
        try patch(directory, path, bank.hash, bank.changes, false);
    }
}

pub fn prepareFonts(directory: std.fs.Dir) !void {
    try directory.makeDir("fonts");
    var fonts = try directory.openDir("fonts", .{});
    defer fonts.close();
    for (@import("fonts.zig").banks) |bank| {
        var path_buffer: [128]u8 = undefined;
        const path = if (std.mem.eql(u8, bank.name, "datapack.unity3d"))
            "UnityDataAssetPack/assets/bin/Data/datapack.unity3d"
        else
            try std.fmt.bufPrint(&path_buffer, "assets/aa/Android/{s}", .{bank.name});
        var temporary_buffer: [160]u8 = undefined;
        const temporary = try std.fmt.bufPrint(&temporary_buffer, "{s}.patch", .{path});
        const source = try directory.openFile(path, .{});
        defer source.close();
        const output = try directory.createFile(temporary, .{ .exclusive = true });
        defer output.close();
        errdefer directory.deleteFile(temporary) catch {};
        var expected: [32]u8 = undefined;
        _ = try std.fmt.hexToBytes(&expected, bank.hash);
        var objects: []const bundle.ObjectEdit = &.{};
        for (@import("font_atlases.zig").banks) |atlas|
            if (std.mem.eql(u8, bank.name, atlas.name)) {
                objects = atlas.objects;
                break;
            };
        try bundle.streamFontsAndObjects(std.heap.page_allocator, source, output, expected, bank.fonts, fonts, objects);
        try directory.rename(temporary, path);
    }
}

fn strippedLayout(name: []const u8) ?[]const bundle.Change {
    const layouts = .{
        .{ layout.phone_name, &layout.phone_changes },
        .{ layout.mission_name, &layout.mission_changes },
        .{ layout.guide_name, &layout.guide_changes },
        .{ layout.title_name, &layout.title_changes },
    };
    inline for (layouts) |entry| if (std.mem.eql(u8, name, entry[0])) return entry[1];
    return null;
}

fn patch(directory: std.fs.Dir, path: []const u8, hash: [32]u8, changes: ?[]const bundle.Change, strip_types: bool) !void {
    var buffer: [160]u8 = undefined;
    const temporary = try std.fmt.bufPrint(&buffer, "{s}.patch", .{path});
    const source = try directory.openFile(path, .{});
    defer source.close();
    const output = try directory.createFile(temporary, .{ .exclusive = true });
    defer output.close();
    errdefer directory.deleteFile(temporary) catch {};
    if (changes) |bytes| {
        if (strip_types)
            try bundle.patchAndStripTypes(std.heap.page_allocator, source, output, hash, bytes)
        else
            try bundle.patch(std.heap.page_allocator, source, output, hash, bytes);
    } else {
        try bundle.stripTypes(std.heap.page_allocator, source, output, hash);
    }
    try directory.rename(temporary, path);
}

// Android 1.0.35: GLES3 first, one mip level skipped, 4 MiB upload buffer.
const core_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "1014df7c7f473729c485a45a06d93b3add91f07ffedc171d57eb8d1907d92dc9") catch unreachable;
    break :hash bytes;
};
const core_changes = [_]bundle.Change{
    .{ .offset = 769112, .before = "\x15\x00\x00\x00", .after = "\x0b\x00\x00\x00" },
    .{ .offset = 769116, .before = "\x0b\x00\x00\x00", .after = "\x15\x00\x00\x00" },
    .{ .offset = 769196, .before = "\x00\x00\x00\x00", .after = "\x01\x00\x00\x00" },
    .{ .offset = 769272, .before = "\x20\x00\x00\x00", .after = "\x04\x00\x00\x00" },
};
