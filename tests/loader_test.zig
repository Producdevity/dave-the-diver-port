const std = @import("std");
const loader = @import("loader");
var finalization_order: u32 = 0;

fn finalized(value: c_int) callconv(.c) void {
    finalization_order = finalization_order * 10 + @as(u32, @intCast(value));
}

fn add(a: c_int, b: c_int) callconv(.c) c_int {
    return a + b;
}

fn lookup(_: ?*anyopaque, name: [:0]const u8) ?usize {
    if (std.mem.eql(u8, name, "host_add")) return @intFromPtr(&add);
    if (std.mem.eql(u8, name, "host_finalize")) return @intFromPtr(&finalized);
    return null;
}

pub fn main() !void {
    const allocator = std.heap.page_allocator;
    const args = try std.process.argsAlloc(allocator);
    defer std.process.argsFree(allocator, args);
    if (args.len != 2) return error.ExpectedFixturePath;
    var image = try loader.Image.open(args[1]);
    defer image.close();
    try image.link(.{ .lookup = lookup });
    const state: *c_int = @ptrFromInt(try image.findSymbol("fixture_state") orelse return error.MissingSymbol);
    if (state.* != 0) return error.BssNotZero;
    try std.testing.expectError(error.ElfNotInitialized, image.finalize());
    const constructors = image.constructors;
    const invalid_constructors = [_]usize{ constructors[0], @intFromPtr(state) };
    image.constructors = &invalid_constructors;
    try std.testing.expectError(error.InvalidElfConstructor, image.initialize());
    if (state.* != 0 or image.initialized) return error.PartialInitialization;
    image.constructors = constructors;
    try image.initialize();
    const run: *const fn () callconv(.c) c_int = @ptrFromInt(try image.findSymbol("fixture_run") orelse return error.MissingSymbol);
    if (run() != 12) return error.RelocationOrConstructorFailure;
    try std.testing.expectError(error.ElfAlreadyInitialized, image.initialize());
    if (finalization_order != 0) return error.PrematureFinalization;
    const finalizers = image.finalizers;
    const invalid = [_]usize{ @intFromPtr(state), finalizers[0] };
    image.finalizers = &invalid;
    try std.testing.expectError(error.InvalidElfFinalizer, image.finalize());
    if (finalization_order != 0 or image.finalized) return error.PartialFinalization;
    image.finalizers = finalizers;
    try image.finalize();
    if (finalization_order != 21) return error.FinalizerOrder;
    try std.testing.expectError(error.ElfAlreadyFinalized, image.finalize());
    if (finalization_order != 21) return error.FinalizerRanTwice;
    std.debug.print("Passed: mapping, BSS, relocations, imports, constructor lifecycle and reverse-order finalization\n", .{});
}
