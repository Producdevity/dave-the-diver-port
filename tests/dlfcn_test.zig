const std = @import("std");
const dl = @import("dlfcn");
var finalized: u32 = 0;
var arrived = std.atomic.Value(u32).init(0);
var gate = std.Thread.ResetEvent{};

fn stopIteration(_: *dl.PhdrInfo, size: usize, _: ?*anyopaque) callconv(.c) c_int {
    std.debug.assert(size == @sizeOf(dl.PhdrInfo));
    return 42;
}

const Iteration = struct {
    set: *dl.libraries.Set,
    target: usize,
    guest_count: usize = 0,
    native_count: usize = 0,

    fn callback(info: *dl.PhdrInfo, size: usize, data: ?*anyopaque) callconv(.c) c_int {
        const self: *@This() = @ptrCast(@alignCast(data.?));
        std.debug.assert(size == 64 and info.headers != null);
        std.debug.assert(info.additions > info.removals);
        for (info.headers.?[0..info.count]) |header| {
            if (header.p_type != std.elf.PT_LOAD) continue;
            const start = info.address + header.p_vaddr;
            if (self.target >= start and self.target - start < header.p_memsz) {
                self.guest_count += 1;
                std.debug.assert(std.mem.endsWith(u8, std.mem.span(info.name.?), "libfixture.so"));
                std.debug.assert(info.tls_module == 0 and info.tls_data == null);
                std.debug.assert(dl.bionic_dl_iterate_phdr(stopIteration, null) == 42);
                var address: dl.AddressInfo = .{};
                std.debug.assert(dl.bionic_dladdr(@ptrFromInt(self.target), &address) == 1);
                std.testing.expectError(error.LibraryLifecycleActive, dl.shutdown(self.set)) catch @panic("iteration allowed loader teardown");
                return 0;
            }
        }
        self.native_count += 1;
        return 0;
    }
};

const HeldIteration = struct {
    entered: std.Thread.ResetEvent = .{},
    release: std.Thread.ResetEvent = .{},
    fn callback(_: *dl.PhdrInfo, _: usize, data: ?*anyopaque) callconv(.c) c_int {
        const self: *@This() = @ptrCast(@alignCast(data.?));
        self.entered.set();
        self.release.wait();
        return 67;
    }
    fn run(self: *@This()) void {
        std.debug.assert(dl.bionic_dl_iterate_phdr(callback, self) == 67);
    }
};

fn add(a: c_int, b: c_int) callconv(.c) c_int {
    return a + b;
}

fn finish(value: c_int) callconv(.c) void {
    std.debug.assert(dl.bionic_dlopen("libfixture.so", 4) == null);
    expectError("LibrarySetStopping: libfixture.so") catch @panic("bridge unavailable during finalization");
    finalized = finalized * 10 + @as(u32, @intCast(value));
}

fn lookup(_: ?*anyopaque, name: [:0]const u8) ?usize {
    if (std.mem.eql(u8, name, "host_add")) return @intFromPtr(&add);
    if (std.mem.eql(u8, name, "host_finalize")) return @intFromPtr(&finish);
    return dl.lookup(name);
}

fn expectError(message: []const u8) !void {
    const current = dl.bionic_dlerror() orelse return error.MissingError;
    try std.testing.expectEqualStrings(message, std.mem.span(current));
    try std.testing.expectEqual(null, dl.bionic_dlerror());
}

fn worker(name: [*:0]const u8) void {
    std.debug.assert(dl.bionic_dlopen(name, 1) == null);
    _ = arrived.fetchAdd(1, .release);
    gate.wait();
    const message = dl.bionic_dlerror() orelse @panic("missing thread error");
    std.debug.assert(std.mem.endsWith(u8, std.mem.span(message), std.mem.span(name)));
    std.debug.assert(dl.bionic_dlerror() == null);
}

pub fn main() !void {
    var heap = std.heap.GeneralPurposeAllocator(.{}){};
    defer std.debug.assert(heap.deinit() == .ok);
    const allocator = heap.allocator();
    const args = try std.process.argsAlloc(allocator);
    defer std.process.argsFree(allocator, args);
    if (args.len != 2) return error.ExpectedFixture;
    try std.testing.expectEqual(42, dl.bionic_dl_iterate_phdr(stopIteration, null));
    try std.testing.expectEqual(null, dl.bionic_dlerror());
    try std.testing.expectEqual(null, dl.bionic_dlopen("libfixture.so", 1));
    try expectError("DynamicLoaderNotBound: libfixture.so");
    const set = try dl.libraries.Set.create(allocator, .{ .lookup = lookup }, &.{"libhost.so"});
    try set.add(args[1]);
    try dl.bind(set);
    const external = dl.bionic_dlopen("libhost.so", 4) orelse return error.ExternalOpenFailed;
    const host_add: *const fn (c_int, c_int) callconv(.c) c_int = @ptrCast(@alignCast(dl.bionic_dlsym(external, "host_add") orelse return error.ExternalSymbolFailed));
    try std.testing.expectEqual(15, host_add(7, 8));
    try std.testing.expectEqual(null, dl.bionic_dlsym(external, "absent_external_symbol"));
    try expectError("LibrarySymbolNotFound: absent_external_symbol");
    try std.testing.expectError(error.LibraryHandlesOpen, dl.shutdown(set));
    try std.testing.expectEqual(0, dl.bionic_dlclose(external));
    try std.testing.expectEqual(null, dl.bionic_dlsym(external, "host_add"));
    try expectError("LibraryHandleClosed: host_add");
    const external_again = dl.bionic_dlopen("libhost.so", 2) orelse return error.ExternalReopenFailed;
    try std.testing.expectEqual(external, external_again);
    try std.testing.expectEqual(0, dl.bionic_dlclose(external_again));
    var info: dl.AddressInfo = .{};
    const image = &set.entries.items[0].image.?;
    try std.testing.expectEqual(0, dl.bionic_dladdr(image.mapping.ptr, &info));
    var unpublished: Iteration = .{ .set = set, .target = @intFromPtr(image.mapping.ptr) };
    try std.testing.expectEqual(0, dl.bionic_dl_iterate_phdr(Iteration.callback, &unpublished));
    try std.testing.expectEqual(0, unpublished.guest_count);
    try std.testing.expectError(error.DynamicLoaderAlreadyBound, dl.bind(set));
    try std.testing.expectEqual(null, dl.bionic_dlopen("libfixture.so", 4));
    try expectError("LibraryNotLoaded: libfixture.so");
    try std.testing.expectEqual(null, dl.bionic_dlopen("libfixture.so", 0x101));
    try expectError("UnsupportedDynamicLoaderFlags: libfixture.so");
    try std.testing.expectEqual(null, dl.bionic_dlopen(null, 1));
    try expectError("UnsupportedDefaultLibraryHandle: dlopen");
    const handle = dl.bionic_dlopen("libfixture.so", 1) orelse return error.OpenFailed;
    try std.testing.expectError(error.LibraryHandlesOpen, dl.shutdown(set));
    try std.testing.expectEqual(null, dl.bionic_dlerror());
    const run: *const fn () callconv(.c) c_int = @ptrCast(@alignCast(dl.bionic_dlsym(handle, "fixture_run") orelse return error.LookupFailed));
    try std.testing.expectEqual(12, run());
    try std.testing.expectEqual(1, dl.bionic_dladdr(run, &info));
    try std.testing.expectEqualStrings(args[1], std.mem.span(info.file.?));
    var iteration: Iteration = .{ .set = set, .target = @intFromPtr(run) };
    try std.testing.expectEqual(0, dl.bionic_dl_iterate_phdr(Iteration.callback, &iteration));
    try std.testing.expectEqual(1, iteration.guest_count);
    try std.testing.expect(iteration.native_count > 0);
    try std.testing.expectEqual(0, set.iterations);
    try std.testing.expectEqual(42, dl.bionic_dl_iterate_phdr(stopIteration, null));
    try std.testing.expectEqual(0, set.iterations);
    try std.testing.expectEqual(@intFromPtr(image.mapping.ptr), @intFromPtr(info.base.?));
    try std.testing.expectEqualStrings("fixture_run", std.mem.span(info.symbol.?));
    try std.testing.expectEqual(@intFromPtr(run), @intFromPtr(info.symbol_address.?));
    try std.testing.expectEqual(1, dl.bionic_dladdr(@ptrFromInt(@intFromPtr(run) + 1), &info));
    try std.testing.expectEqualStrings("fixture_run", std.mem.span(info.symbol.?));
    const data = dl.bionic_dlsym(handle, "fixture_value").?;
    try std.testing.expectEqual(1, dl.bionic_dladdr(@ptrFromInt(@intFromPtr(data) + 3), &info));
    try std.testing.expectEqualStrings("fixture_value", std.mem.span(info.symbol.?));
    try std.testing.expectEqual(data, info.symbol_address.?);
    try std.testing.expectEqual(1, dl.bionic_dladdr(image.mapping.ptr, &info));
    try std.testing.expectEqual(null, info.symbol);
    try std.testing.expectEqual(null, info.symbol_address);
    var gap_checked = false;
    for (image.headers[0..image.header_count]) |segment| {
        if (segment.p_type != std.elf.PT_LOAD) continue;
        const end = segment.p_vaddr + segment.p_memsz;
        if (end >= image.mapping.len) continue;
        var covered = false;
        for (image.headers[0..image.header_count]) |other| {
            if (other.p_type == std.elf.PT_LOAD and end >= other.p_vaddr and end - other.p_vaddr < other.p_memsz) covered = true;
        }
        if (!covered) {
            try std.testing.expectEqual(0, dl.bionic_dladdr(@ptrFromInt(@intFromPtr(image.mapping.ptr) + end), &info));
            gap_checked = true;
        }
    }
    try std.testing.expect(gap_checked);
    try std.testing.expectEqual(0, dl.bionic_dladdr(@ptrFromInt(1), &info));
    try std.testing.expectEqual(1, dl.bionic_dladdr(&add, &info));
    try std.testing.expect(info.file != null and info.base != null);
    const second = dl.bionic_dlopen("libfixture.so", 0x1006) orelse return error.NoLoadFailed;
    try std.testing.expectEqual(handle, second);
    try std.testing.expectEqual(null, dl.bionic_dlsym(handle, "missing_symbol"));
    try std.testing.expectEqual(1, dl.bionic_dladdr(run, &info));
    try std.testing.expectEqual(0, dl.bionic_dlclose(second));
    try expectError("LibrarySymbolNotFound: missing_symbol");
    try std.testing.expectEqual(null, dl.bionic_dlsym(@ptrFromInt(7), "fixture_run"));
    try expectError("InvalidLibraryHandle: fixture_run");
    try std.testing.expectEqual(null, dl.bionic_dlsym(null, "fixture_run"));
    try expectError("InvalidLibraryHandle: fixture_run");
    try std.testing.expectEqual(-1, dl.bionic_dlclose(null));
    try expectError("InvalidLibraryHandle: dlclose");
    try std.testing.expectEqual(0, dl.bionic_dlclose(handle));
    try std.testing.expectEqual(1, dl.bionic_dladdr(run, &info));
    try std.testing.expectEqualStrings(args[1], std.mem.span(info.file.?));
    try std.testing.expectEqual(-1, dl.bionic_dlclose(handle));
    try expectError("LibraryHandleClosed: dlclose");
    try std.testing.expectEqual(0, finalized);
    const retained = dl.bionic_dlopen("libfixture.so", 4) orelse return error.RetainedNoLoadFailed;
    try std.testing.expectEqual(handle, retained);
    try std.testing.expectEqual(0, dl.bionic_dlclose(retained));
    try std.testing.expectEqual(null, dl.bionic_dlopen("main-thread", 1));
    const first_thread = try std.Thread.spawn(.{}, worker, .{"first-thread"});
    const second_thread = try std.Thread.spawn(.{}, worker, .{"second-thread"});
    while (arrived.load(.acquire) != 2) std.Thread.yield() catch {};
    gate.set();
    first_thread.join();
    second_thread.join();
    try expectError("UnknownLibrary: main-thread");
    const long_name: [700:0]u8 = @splat('x');
    try std.testing.expectEqual(null, dl.bionic_dlopen(&long_name, 1));
    try expectError("UnknownLibrary");
    var held: HeldIteration = .{};
    const iterator_thread = try std.Thread.spawn(.{}, HeldIteration.run, .{&held});
    {
        defer {
            held.release.set();
            iterator_thread.join();
        }
        try held.entered.timedWait(2 * std.time.ns_per_s);
        try std.testing.expectError(error.LibraryLifecycleActive, dl.shutdown(set));
    }
    try std.testing.expectEqual(0, set.iterations);
    try dl.unbind(set);
    try std.testing.expectError(error.DynamicLoaderBindingMismatch, dl.unbind(set));
    try dl.bind(set);
    try dl.shutdown(set);
    try std.testing.expectEqual(21, finalized);
    try std.testing.expectEqual(null, dl.bionic_dlopen("libfixture.so", 1));
    try expectError("DynamicLoaderNotBound: libfixture.so");
    std.debug.print("Passed: Android dynamic-loader ABI, address/symbol lookup, flags, symbol calls, handles, bounded errors and thread-local error consumption\n", .{});
}
