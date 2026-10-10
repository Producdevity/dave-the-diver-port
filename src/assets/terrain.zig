const std = @import("std");
const serialized = @import("serialized_file.zig");
const bundle = @import("object_recipe.zig");
const bake = @import("mesh_bake.zig");
const layout = @import("terrain_layout.zig");

const Context = struct {
    allocator: std.mem.Allocator,
    meshes: *serialized.File,
    instances: []const layout.Instance,
    world: ?bake.World = null,

    fn deinit(self: *Context) void {
        if (self.world) |*world| world.deinit();
    }

    pub fn derive(self: *Context, file: *serialized.File, index: u16) ![]u8 {
        if (index >= self.instances.len) return error.InvalidObjectRecipe;
        if (self.world == null) self.world = bake.World.init(self.allocator, file);
        const instance = self.instances[index];
        if (instance.layout >= layout.layouts.len) return error.InvalidObjectRecipe;
        return bake.bake(self.allocator, self.meshes, &self.world.?, layout.layouts[instance.layout], .{
            .transform = instance.transform,
            .bones = &instance.bones,
        });
    }
};

pub fn convert(allocator: std.mem.Allocator, meshes: *serialized.File, input: std.fs.File, output: std.fs.File, comptime index: usize) !void {
    const recipe = switch (index) {
        0 => @import("terrain_region_1_recipe.zig"),
        1 => @import("terrain_region_2_recipe.zig"),
        2 => @import("terrain_region_3_recipe.zig"),
        else => @compileError("invalid terrain region"),
    };
    var context = Context{ .allocator = allocator, .meshes = meshes, .instances = layout.banks[index].instances };
    defer context.deinit();
    try bundle.convertWithContext(allocator, input, output, recipe, &context);
}

pub fn prepare(directory: std.fs.Dir) !void {
    const allocator = std.heap.page_allocator;
    const mesh_file = try directory.openFile("assets/aa/Android/" ++ layout.source_name, .{});
    defer mesh_file.close();
    var source = try serialized.Source.open(allocator, mesh_file, layout.source_hash);
    defer source.deinit();
    if (source.nodes.len == 0) return error.InvalidObjectRecipe;
    var meshes = try serialized.File.open(allocator, &source, source.nodes[0]);
    defer meshes.deinit();
    inline for (layout.banks, 0..) |bank, index| {
        const path = "assets/aa/Android/" ++ bank.name;
        const temporary = path ++ ".patch";
        const input = try directory.openFile(path, .{});
        defer input.close();
        const output = try directory.createFile(temporary, .{ .exclusive = true });
        defer output.close();
        errdefer directory.deleteFile(temporary) catch {};
        try convert(allocator, &meshes, input, output, index);
        try directory.rename(temporary, path);
    }
}
