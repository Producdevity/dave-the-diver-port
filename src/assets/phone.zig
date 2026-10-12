const std = @import("std");
const hierarchy = @import("hierarchy.zig");
const rebuild = @import("bundle_rebuild.zig");
const types = @import("type_trees.zig");
const recipe = @import("phone_recipe.zig");
const Object = @import("serialized_file.zig").Object;
const cab = "CAB-d0a7e923a6b6c99a6838bb2d87446996";
const app_cab = "CAB-" ++ digest: {
    var bytes: [16]u8 = undefined;
    std.crypto.hash.Md5.hash("portmaster-dave-phone-apps-1", &bytes, .{});
    break :digest std.fmt.bytesToHex(bytes, .lower);
};
const external_id = 85;
const ScriptReferences = std.AutoHashMap([12]u8, void);
pub const bundle_name = "289af80ca492027a13e12090206a1679.bundle";
pub const expected = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "d47888479707c2fb26b0b1c0005c834af61e882e619b6cca5155272238020474") catch unreachable;
    break :hash bytes;
};

pub fn prepare(directory: std.fs.Dir) !void {
    const path = "assets/aa/Android/" ++ bundle_name;
    const input = try directory.openFile(path, .{});
    defer input.close();
    const shell = try directory.createFile(path ++ ".patch", .{ .exclusive = true });
    defer shell.close();
    errdefer directory.deleteFile(path ++ ".patch") catch {};
    const apps = try directory.createFile("phone-apps.bundle", .{ .exclusive = true });
    defer apps.close();
    errdefer directory.deleteFile("phone-apps.bundle") catch {};
    try split(std.heap.page_allocator, input, shell, apps);
    try directory.rename(path ++ ".patch", path);
}

pub fn split(allocator: std.mem.Allocator, input: std.fs.File, shell: std.fs.File, apps: std.fs.File) !void {
    var source = try rebuild.Source.open(allocator, input, expected);
    defer source.deinit();
    if (source.nodes.len != 2 or !std.mem.eql(u8, source.nodes[0].name, cab)) return error.UnsupportedGameVersion;
    var file = try hierarchy.File.open(allocator, &source, source.nodes[0]);
    defer file.deinit();
    var roots: [recipe.panels.len]Object = undefined;
    for (recipe.panels, &roots) |panel, *root| root.* = try file.find(panel.transform);
    const owners = try hierarchy.ownership(allocator, &file, &roots);
    defer allocator.free(owners);
    var scripts = ScriptReferences.init(allocator);
    defer scripts.deinit();
    for (file.objects, owners) |entry, owner| {
        if (entry.class != 114 or owner != 255) continue;
        var pointer: [12]u8 = undefined;
        try file.read(entry, 16, &pointer);
        try scripts.put(pointer, {});
    }
    const object = try file.find(1);
    if (object.class != 142) return error.InvalidPhoneBundle;
    const original = try allocator.alloc(u8, object.size);
    defer allocator.free(original);
    try file.read(object, 0, original);
    const parsed = try AssetBundle.parse(original);
    if (parsed.preloads.len != 45313 * 12 or parsed.containers[0].count != 46 or parsed.containers[1].count != 45267)
        return error.InvalidPhoneBundle;
    const metadata = try allocator.alloc(u8, 48 + file.metadata_size);
    defer allocator.free(metadata);
    try source.readAt(file.node.offset, metadata);
    const keep = try allocator.alloc(bool, file.objects.len);
    defer allocator.free(keep);
    const payload = try allocator.alloc(u8, 4 * 1024 * 1024);
    defer allocator.free(payload);
    for ([_]bool{ true, false }) |app| {
        const data = file.cached_data.?;
        try source.readAt(file.node.offset + file.data_offset, data);
        const edits = if (app) &recipe.app_edits else &recipe.shell_edits;
        for (edits) |edit| {
            const target = try file.find(edit.id);
            if (edit.offset > target.size or edit.before.len > target.size - edit.offset or edit.before.len != edit.after.len)
                return error.InvalidPhoneBundle;
            const bytes = data[@intCast(target.offset + edit.offset)..][0..edit.before.len];
            if (!std.mem.eql(u8, bytes, edit.before)) return error.UnexpectedOriginalData;
            @memcpy(bytes, edit.after);
        }
        for (file.objects, owners, keep) |entry, owner, *retained| {
            retained.* = entry.id == 1 or ((owner != 255) == app);
            if (!retained.*) @memset(data[@intCast(entry.offset)..][0..entry.size], 0);
        }
        const asset = try parsed.encode(payload, &file, owners, &scripts, app);
        var replacements: [2]types.Replacement = undefined;
        var count: usize = 1;
        const append_offset = std.mem.alignForward(u64, file.node.length, 8);
        const size = if (app) append_offset + asset.len else file.node.length;
        replacements[0] = .{ .index = object.index, .offset = if (app) append_offset - file.data_offset else object.offset, .size = @intCast(asset.len) };
        @memset(data[@intCast(object.offset)..][0..object.size], 0);
        if (!app) {
            if (asset.len > object.size) return error.InvalidPhoneBundle;
            @memcpy(data[@intCast(object.offset)..][0..asset.len], asset);
            const parent = try file.find(-951095365770854970);
            const bytes = data[@intCast(parent.offset)..][0..parent.size];
            const children = std.mem.readInt(u32, bytes[52..56], .little);
            if (children != 22) return error.InvalidPhoneBundle;
            var retained: u32 = 0;
            for (0..children) |index| {
                const pointer = bytes[56 + index * 12 ..][0..12];
                if (std.mem.readInt(u32, pointer[0..4], .little) != 0) return error.InvalidPhoneBundle;
                const id = std.mem.readInt(i64, pointer[4..12], .little);
                var panel = false;
                for (recipe.panels) |entry| panel = panel or entry.transform == id;
                if (!panel) {
                    std.mem.copyForwards(u8, bytes[56 + retained * 12 ..][0..12], pointer);
                    retained += 1;
                }
            }
            if (retained != 1) return error.InvalidPhoneBundle;
            const old_tail = 56 + children * 12;
            const new_tail = 56 + retained * 12;
            std.mem.copyForwards(u8, bytes[new_tail..][0 .. bytes.len - old_tail], bytes[old_tail..]);
            std.mem.writeInt(u32, bytes[52..56], retained, .little);
            const new_size = parent.size - (children - retained) * 12;
            @memset(bytes[new_size..], 0);
            replacements[1] = .{ .index = parent.index, .offset = parent.offset, .size = new_size };
            count = 2;
        }
        const selected = try types.select(allocator, metadata, .{
            .keep = keep,
            .replacements = replacements[0..count],
            .added_external = if (app) "archive:/" ++ cab ++ "/" ++ cab else null,
            .file_size = size,
        });
        defer allocator.free(selected);
        var parts = std.ArrayList(rebuild.Part).init(allocator);
        defer parts.deinit();
        try parts.append(.{ .literal = selected });
        try parts.append(.{ .zeros = file.data_offset - selected.len });
        var at: usize = 0;
        while (at < data.len) {
            const end = @min(at + 4 * 1024 * 1024, data.len);
            try parts.append(.{ .literal = data[at..end] });
            at = end;
        }
        if (app) {
            try parts.append(.{ .zeros = append_offset - file.node.length });
            try parts.append(.{ .literal = asset });
        }
        const node = rebuild.Node{ .name = if (app) app_cab else cab, .flags = file.node.flags, .parts = parts.items };
        if (app) {
            try rebuild.rebuild(allocator, &source, apps, &.{node});
        } else {
            const resource = source.nodes[1];
            try rebuild.rebuild(allocator, &source, shell, &.{ node, .{
                .name = resource.name,
                .flags = resource.flags,
                .parts = &.{.{ .copy = .{ .offset = resource.offset, .length = resource.length } }},
            } });
        }
    }
}

const Container = struct { name: []const u8, index: u32, count: u32, pointer: []const u8 };
const AssetBundle = struct {
    name: []const u8,
    preloads: []const u8,
    containers: [2]Container,
    main: []const u8,
    asset_name: []const u8,
    dependency_count: u32,
    dependencies: []const u8,
    tail: []const u8,

    fn parse(bytes: []const u8) !AssetBundle {
        var input = Cursor{ .bytes = bytes };
        const name = try input.string();
        const preloads = try input.take(@as(usize, try input.integer()) * 12);
        if (try input.integer() != 2) return error.InvalidPhoneBundle;
        var containers: [2]Container = undefined;
        for (&containers) |*entry| {
            entry.* = .{ .name = try input.string(), .index = try input.integer(), .count = try input.integer(), .pointer = try input.take(12) };
            if (entry.index > preloads.len / 12 or entry.count > preloads.len / 12 - entry.index) return error.InvalidPhoneBundle;
        }
        const main = try input.take(24);
        const asset_name = try input.string();
        const dependency_count = try input.integer();
        if (dependency_count != 83) return error.InvalidPhoneBundle;
        const start = input.position;
        for (0..dependency_count) |_| _ = try input.string();
        return .{ .name = name, .preloads = preloads, .containers = containers, .main = main, .asset_name = asset_name, .dependency_count = dependency_count, .dependencies = bytes[start..input.position], .tail = bytes[input.position..] };
    }

    fn include(self: AssetBundle, file: *hierarchy.File, owners: []const u8, scripts: *const ScriptReferences, index: usize, app: ?u8) !bool {
        const pointer = self.preloads[index * 12 ..][0..12];
        const id = std.mem.readInt(i64, pointer[4..12], .little);
        const local = std.mem.readInt(u32, pointer[0..4], .little) == 0 and id != 0;
        const owner = if (local) owners[(try file.find(id)).index] else 255;
        if (app) |panel| return owner == 255 or owner == panel;
        if (index < 46) return true;
        if (owner != 255) return false;
        if (scripts.contains(pointer.*)) return true;
        for (recipe.excluded_preloads) |range| if (index >= range[0] and index < range[1]) return false;
        return true;
    }

    fn encode(self: AssetBundle, buffer: []u8, file: *hierarchy.File, owners: []const u8, scripts: *const ScriptReferences, app: bool) ![]const u8 {
        var stream = std.io.fixedBufferStream(buffer);
        const writer = stream.writer();
        try writeString(writer, &stream, if (app) "portmaster-phone-apps.bundle" else self.name);
        const count_at = stream.pos;
        try writer.writeInt(u32, 0, .little);
        var counts: [recipe.panels.len]u32 = @splat(0);
        const entries = if (app) recipe.panels.len else self.containers.len;
        var total: u32 = 0;
        for (0..entries) |entry| {
            const begin: usize = if (app) 0 else self.containers[entry].index;
            const end = if (app) self.preloads.len / 12 else begin + self.containers[entry].count;
            for (begin..end) |index| {
                if (!try self.include(file, owners, scripts, index, if (app) @intCast(entry) else null)) continue;
                var pointer: [12]u8 = undefined;
                @memcpy(&pointer, self.preloads[index * 12 ..][0..12]);
                const id = std.mem.readInt(i64, pointer[4..12], .little);
                if (app and id != 0 and id != 1 and std.mem.readInt(u32, pointer[0..4], .little) == 0 and owners[(try file.find(id)).index] == 255)
                    std.mem.writeInt(u32, pointer[0..4], external_id, .little);
                try writer.writeAll(&pointer);
                counts[entry] += 1;
                total += 1;
            }
        }
        std.mem.writeInt(u32, buffer[count_at..][0..4], total, .little);
        try writer.writeInt(u32, @intCast(entries), .little);
        var start: u32 = 0;
        for (0..entries) |entry| {
            try writeString(writer, &stream, if (app) recipe.panels[entry].asset else self.containers[entry].name);
            try writer.writeInt(u32, start, .little);
            try writer.writeInt(u32, counts[entry], .little);
            if (app) {
                try writer.writeInt(u32, 0, .little);
                try writer.writeInt(i64, recipe.panels[entry].go, .little);
            } else try writer.writeAll(self.containers[entry].pointer);
            start += counts[entry];
        }
        try writer.writeAll(self.main);
        try writeString(writer, &stream, if (app) "portmaster-phone-apps.bundle" else self.asset_name);
        try writer.writeInt(u32, self.dependency_count + @as(u32, @intFromBool(app)), .little);
        try writer.writeAll(self.dependencies);
        if (app) try writeString(writer, &stream, "cab-d0a7e923a6b6c99a6838bb2d87446996");
        try writer.writeAll(self.tail);
        if (!app and (counts[0] != 46 or counts[1] != 4754)) return error.InvalidPhoneBundle;
        return buffer[0..stream.pos];
    }
};

fn writeString(writer: anytype, stream: anytype, string: []const u8) !void {
    try writer.writeInt(u32, @intCast(string.len), .little);
    try writer.writeAll(string);
    try writer.writeByteNTimes(0, std.mem.alignForward(usize, stream.pos, 4) - stream.pos);
}

const Cursor = struct {
    bytes: []const u8,
    position: usize = 0,
    fn take(self: *Cursor, count: usize) ![]const u8 {
        if (count > self.bytes.len - self.position) return error.InvalidPhoneBundle;
        defer self.position += count;
        return self.bytes[self.position..][0..count];
    }
    fn integer(self: *Cursor) !u32 {
        return std.mem.readInt(u32, (try self.take(4))[0..4], .little);
    }
    fn string(self: *Cursor) ![]const u8 {
        const length = try self.integer();
        const result = try self.take(length);
        _ = try self.take(std.mem.alignForward(usize, self.position, 4) - self.position);
        return result;
    }
};
