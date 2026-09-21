const std = @import("std");
pub const libraries = @import("libraries.zig");
const c = @cImport({
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("dlfcn.h");
    @cInclude("link.h");
});
pub const AddressInfo = libraries.AddressInfo;
pub const PhdrInfo = extern struct {
    address: usize,
    name: ?[*:0]const u8,
    headers: ?[*]const std.elf.Elf64_Phdr,
    count: u16,
    additions: u64,
    removals: u64,
    tls_module: usize,
    tls_data: ?*anyopaque,
};
pub const PhdrCallback = *const fn (*PhdrInfo, usize, ?*anyopaque) callconv(.c) c_int;
comptime {
    std.debug.assert(@sizeOf(AddressInfo) == 32 and @alignOf(AddressInfo) == 8);
    std.debug.assert(@sizeOf(c.Dl_info) == @sizeOf(AddressInfo) and @alignOf(c.Dl_info) == @alignOf(AddressInfo));
    for (.{ "file", "base", "symbol", "symbol_address" }, .{ "dli_fname", "dli_fbase", "dli_sname", "dli_saddr" }) |owned, native|
        std.debug.assert(@offsetOf(AddressInfo, owned) == @offsetOf(c.Dl_info, native));
    std.debug.assert(@sizeOf(PhdrInfo) == 64 and @sizeOf(c.struct_dl_phdr_info) == 64);
    std.debug.assert(@alignOf(PhdrInfo) == 8 and @sizeOf(std.elf.Elf64_Phdr) == 56);
    for (.{ "address", "name", "headers", "count", "additions", "removals", "tls_module", "tls_data" }, .{ "dlpi_addr", "dlpi_name", "dlpi_phdr", "dlpi_phnum", "dlpi_adds", "dlpi_subs", "dlpi_tls_modid", "dlpi_tls_data" }) |owned, native|
        std.debug.assert(@offsetOf(PhdrInfo, owned) == @offsetOf(c.struct_dl_phdr_info, native));
}
var active = std.atomic.Value(?*libraries.Set).init(null);
threadlocal var error_buffer: [512:0]u8 = @splat(0);
threadlocal var error_pending = false;

// Bind before starting guest workers. After joining them, shutdown keeps the
// bridge available to finalizers, destroys the set and clears the binding.
pub fn bind(set: *libraries.Set) !void {
    if (active.cmpxchgStrong(null, set, .acq_rel, .acquire) != null) return error.DynamicLoaderAlreadyBound;
}

pub fn unbind(set: *libraries.Set) !void {
    if (active.cmpxchgStrong(set, null, .acq_rel, .acquire) != null) return error.DynamicLoaderBindingMismatch;
}

pub fn shutdown(set: *libraries.Set) !void {
    if (active.load(.acquire) != set) return error.DynamicLoaderBindingMismatch;
    try set.deinit();
    active.store(null, .release);
}

fn fail(err: anyerror, detail: []const u8) void {
    const formatted: ?[:0]u8 = std.fmt.bufPrintZ(&error_buffer, "{s}: {s}", .{ @errorName(err), detail }) catch null;
    if (formatted == null) {
        const name = @errorName(err);
        @memcpy(error_buffer[0..name.len], name);
        error_buffer[name.len] = 0;
    }
    error_pending = true;
}

fn current() !*libraries.Set {
    return active.load(.acquire) orelse error.DynamicLoaderNotBound;
}

fn entry(handle: ?*anyopaque) !*libraries.Entry {
    const address = @intFromPtr(handle orelse return error.InvalidLibraryHandle);
    if (address % @alignOf(libraries.Entry) != 0) return error.InvalidLibraryHandle;
    return @ptrFromInt(address);
}

pub export fn bionic_dlopen(path: ?[*:0]const u8, flags: c_int) ?*anyopaque {
    const name = if (path) |value| std.mem.span(value) else {
        fail(error.UnsupportedDefaultLibraryHandle, "dlopen");
        return null;
    };
    if (flags & ~@as(c_int, 0x1007) != 0) {
        fail(error.UnsupportedDynamicLoaderFlags, name);
        return null;
    }
    const set = current() catch |err| {
        fail(err, name);
        return null;
    };
    const result = if (flags & 4 != 0) set.openLoaded(name) else set.open(name);
    return result catch |err| {
        fail(err, name);
        return null;
    };
}

pub export fn bionic_dlsym(handle: ?*anyopaque, symbol: ?[*:0]const u8) ?*anyopaque {
    const name = if (symbol) |value| std.mem.span(value) else {
        fail(error.InvalidSymbolName, "dlsym");
        return null;
    };
    const set = current() catch |err| {
        fail(err, name);
        return null;
    };
    const library = entry(handle) catch |err| {
        fail(err, name);
        return null;
    };
    const address = set.symbol(library, name) catch |err| {
        fail(err, name);
        return null;
    };
    if (address) |value| return @ptrFromInt(value);
    fail(error.LibrarySymbolNotFound, name);
    return null;
}

pub export fn bionic_dlclose(handle: ?*anyopaque) c_int {
    const set = current() catch |err| {
        fail(err, "dlclose");
        return -1;
    };
    const library = entry(handle) catch |err| {
        fail(err, "dlclose");
        return -1;
    };
    set.close(library) catch |err| {
        fail(err, "dlclose");
        return -1;
    };
    return 0;
}

pub export fn bionic_dlerror() ?[*:0]const u8 {
    if (!error_pending) return null;
    error_pending = false;
    return &error_buffer;
}

pub export fn bionic_dladdr(address: ?*const anyopaque, result: *AddressInfo) c_int {
    if (active.load(.acquire)) |set| {
        if (set.addressInfo(@intFromPtr(address))) |info| {
            result.* = info;
            return 1;
        }
    }
    return c.dladdr(address, @ptrCast(result));
}

const NativeIteration = struct {
    callback: PhdrCallback,
    data: ?*anyopaque,
    additions: u64,
};

fn nativeIteration(info: [*c]c.struct_dl_phdr_info, size: usize, data: ?*anyopaque) callconv(.c) c_int {
    const context: *NativeIteration = @ptrCast(@alignCast(data.?));
    std.debug.assert(size >= @sizeOf(PhdrInfo));
    var copy: PhdrInfo = @as(*const PhdrInfo, @ptrCast(info)).*;
    copy.additions +%= context.additions;
    return context.callback(&copy, @sizeOf(PhdrInfo), context.data);
}

fn nativeCounts(info: [*c]c.struct_dl_phdr_info, size: usize, data: ?*anyopaque) callconv(.c) c_int {
    std.debug.assert(size >= @sizeOf(PhdrInfo));
    const counts: *[2]u64 = @ptrCast(@alignCast(data.?));
    counts.* = .{ info.*.dlpi_adds, info.*.dlpi_subs };
    return 1;
}

pub export fn bionic_dl_iterate_phdr(callback: PhdrCallback, data: ?*anyopaque) c_int {
    var native: NativeIteration = .{ .callback = callback, .data = data, .additions = 0 };
    if (active.load(.acquire)) |set| {
        const snapshot = set.beginIteration();
        defer set.endIteration();
        native.additions = snapshot.additions;
        var counts: [2]u64 = .{ 0, 0 };
        _ = c.dl_iterate_phdr(nativeCounts, &counts);
        for (0..snapshot.count) |index| {
            const library = set.iterationEntry(index) orelse continue;
            var info: PhdrInfo = .{
                .address = @intFromPtr(library.image.?.mapping.ptr),
                .name = library.path.ptr,
                .headers = &library.image.?.headers,
                .count = @intCast(library.image.?.header_count),
                .additions = counts[0] +% snapshot.additions,
                .removals = counts[1],
                .tls_module = 0,
                .tls_data = null,
            };
            const result = callback(&info, @sizeOf(PhdrInfo), data);
            if (result != 0) return result;
        }
        return c.dl_iterate_phdr(nativeIteration, &native);
    }
    return c.dl_iterate_phdr(nativeIteration, &native);
}

pub fn lookup(name: []const u8) ?usize {
    if (std.mem.eql(u8, name, "dlopen")) return @intFromPtr(&bionic_dlopen);
    if (std.mem.eql(u8, name, "dlsym")) return @intFromPtr(&bionic_dlsym);
    if (std.mem.eql(u8, name, "dlclose")) return @intFromPtr(&bionic_dlclose);
    if (std.mem.eql(u8, name, "dlerror")) return @intFromPtr(&bionic_dlerror);
    if (std.mem.eql(u8, name, "dladdr")) return @intFromPtr(&bionic_dladdr);
    if (std.mem.eql(u8, name, "dl_iterate_phdr")) return @intFromPtr(&bionic_dl_iterate_phdr);
    return null;
}
