const std = @import("std");
pub const libraries = @import("libraries.zig");
const c = @cImport({
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("dlfcn.h");
});
pub const AddressInfo = libraries.AddressInfo;
comptime {
    std.debug.assert(@sizeOf(AddressInfo) == 32 and @alignOf(AddressInfo) == 8);
    std.debug.assert(@sizeOf(c.Dl_info) == @sizeOf(AddressInfo) and @alignOf(c.Dl_info) == @alignOf(AddressInfo));
    for (.{ "file", "base", "symbol", "symbol_address" }, .{ "dli_fname", "dli_fbase", "dli_sname", "dli_saddr" }) |owned, native|
        std.debug.assert(@offsetOf(AddressInfo, owned) == @offsetOf(c.Dl_info, native));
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

pub fn lookup(name: []const u8) ?usize {
    if (std.mem.eql(u8, name, "dlopen")) return @intFromPtr(&bionic_dlopen);
    if (std.mem.eql(u8, name, "dlsym")) return @intFromPtr(&bionic_dlsym);
    if (std.mem.eql(u8, name, "dlclose")) return @intFromPtr(&bionic_dlclose);
    if (std.mem.eql(u8, name, "dlerror")) return @intFromPtr(&bionic_dlerror);
    if (std.mem.eql(u8, name, "dladdr")) return @intFromPtr(&bionic_dladdr);
    return null;
}
