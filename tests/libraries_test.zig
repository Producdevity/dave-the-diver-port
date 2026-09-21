const std = @import("std");
const libraries = @import("libraries");
var finalization_order: u32 = 0;
var active: *libraries.Set = undefined;
var reentered = false;

fn finalized(value: c_int) callconv(.c) void {
    finalization_order = finalization_order * 10 + @as(u32, @intCast(value));
}

fn add(a: c_int, b: c_int) callconv(.c) c_int {
    if (!reentered) {
        reentered = true;
        const handle = active.open("libfixture.so") catch @panic("constructor reentry failed");
        active.close(handle) catch @panic("constructor close failed");
        std.testing.expectError(error.LibraryLifecycleActive, active.deinit()) catch @panic("premature teardown");
    }
    return a + b;
}

fn lookup(_: ?*anyopaque, name: [:0]const u8) ?usize {
    if (std.mem.eql(u8, name, "host_add")) return @intFromPtr(&add);
    if (std.mem.eql(u8, name, "host_finalize")) return @intFromPtr(&finalized);
    return null;
}

fn worker(set: *libraries.Set, name: []const u8, symbol: [:0]const u8) void {
    for (0..100) |_| {
        const handle = set.open(name) catch @panic("concurrent open failed");
        const address = set.symbol(handle, symbol) catch @panic("concurrent lookup failed");
        std.debug.assert(address != null);
        set.close(handle) catch @panic("concurrent close failed");
    }
}

fn externalScenario(allocator: std.mem.Allocator) !void {
    const set = try libraries.Set.create(allocator, .{ .lookup = lookup }, &.{"libhost.so"});
    defer set.deinit() catch @panic("external cleanup failed");
    try std.testing.expectError(error.UnknownLibrary, set.open("libunknown.so"));
    const handle = try set.openLoaded("libhost.so");
    try std.testing.expectEqual(null, handle.image);
    const second = try set.open("libhost.so");
    try std.testing.expectEqual(handle, second);
    try std.testing.expectEqual(@intFromPtr(&finalized), try set.symbol(handle, "host_finalize"));
    try std.testing.expectEqual(null, try set.symbol(handle, "unknown_symbol"));
    try std.testing.expectError(error.LibraryHandlesOpen, set.deinit());
    const snapshot = set.beginIteration();
    try std.testing.expectEqual(0, snapshot.additions);
    for (0..snapshot.count) |index| try std.testing.expectEqual(null, set.iterationEntry(index));
    set.endIteration();
    try std.testing.expectEqual(null, set.addressInfo(@intFromPtr(&finalized)));
    try set.close(handle);
    try set.close(second);
    try std.testing.expectError(error.LibraryHandleClosed, set.close(handle));
    try std.testing.expectError(error.LibraryHandleClosed, set.symbol(handle, "host_finalize"));
    const reopened = try set.openLoaded("libhost.so");
    try std.testing.expectEqual(handle, reopened);
    try set.close(reopened);
}

fn allocationScenario(allocator: std.mem.Allocator, fixture: []const u8, dependent: []const u8) !void {
    finalization_order = 0;
    reentered = false;
    active = try libraries.Set.create(allocator, .{ .lookup = lookup }, &.{});
    defer active.deinit() catch @panic("allocation cleanup failed");
    try active.add(dependent);
    try active.add(fixture);
    const handle = try active.open("libdependent.so");
    try active.close(handle);
}

pub fn main() !void {
    var allocator_state = std.heap.GeneralPurposeAllocator(.{}){};
    defer std.debug.assert(allocator_state.deinit() == .ok);
    const allocator = allocator_state.allocator();
    const args = try std.process.argsAlloc(allocator);
    defer std.process.argsFree(allocator, args);
    if (args.len != 3) return error.ExpectedFixtureAndDependent;
    active = try libraries.Set.create(allocator, .{ .lookup = lookup }, &.{});
    try active.add(args[2]);
    try active.add(args[1]);
    try std.testing.expectError(error.DuplicateLibrary, active.add(args[1]));
    const dependent = try active.open("libdependent.so");
    try std.testing.expect(reentered);
    try std.testing.expectError(error.LibrarySetStarted, active.add(args[1]));
    const state: *const c_int = @ptrFromInt((try active.symbol(dependent, "dependent_state")).?);
    try std.testing.expectEqual(13, state.*);
    const run: *const fn () callconv(.c) c_int = @ptrFromInt((try active.symbol(dependent, "fixture_run")).?);
    try std.testing.expectEqual(12, run());
    try std.testing.expectEqual(null, try active.symbol(dependent, "absent"));
    try std.testing.expectError(error.LibraryHandlesOpen, active.deinit());
    try std.testing.expectError(error.InvalidLibraryHandle, active.close(@ptrFromInt(16)));
    var threads: [4]std.Thread = undefined;
    for (&threads) |*thread| thread.* = try std.Thread.spawn(.{}, worker, .{ active, "libdependent.so", "fixture_run" });
    for (threads) |thread| thread.join();
    const second = try active.open(args[2]);
    try std.testing.expect(second == dependent);
    try active.close(dependent);
    try active.close(second);
    try std.testing.expectEqual(0, finalization_order);
    try std.testing.expectError(error.LibraryHandleClosed, active.close(second));
    try std.testing.expectError(error.LibraryHandleClosed, active.symbol(second, "dependent_state"));
    const reopened = try active.open("libdependent.so");
    try std.testing.expect(reopened == second);
    try std.testing.expectEqual(13, state.*);
    try active.close(reopened);
    try active.deinit();
    try std.testing.expectEqual(321, finalization_order);

    const incomplete = try libraries.Set.create(allocator, .{ .lookup = lookup }, &.{});
    try incomplete.add(args[2]);
    try std.testing.expectError(error.UnknownLibraryDependency, incomplete.open("libdependent.so"));
    try std.testing.expectError(error.LibraryLoadFailed, incomplete.open("libdependent.so"));
    try incomplete.deinit();
    try std.testing.checkAllAllocationFailures(allocator, allocationScenario, .{ args[1], args[2] });
    try externalScenario(allocator);
    try std.testing.checkAllAllocationFailures(allocator, externalScenario, .{});
    const external = try libraries.Set.create(allocator, .{ .lookup = lookup }, &.{"libhost.so"});
    for (&threads) |*thread| thread.* = try std.Thread.spawn(.{}, worker, .{ external, "libhost.so", "host_finalize" });
    for (threads) |thread| thread.join();
    try external.deinit();
    std.debug.print("Passed: guest dependencies, scoped symbols, constructor reentry, concurrent guest/external handles, retained mappings, ordered shutdown and allocation-failure cleanup\n", .{});
}
