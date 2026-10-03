const std = @import("std");

pub const Callbacks = extern struct {
    allocate: *const fn (usize) callconv(.c) ?*anyopaque,
    aligned_allocate: *const fn (usize, usize) callconv(.c) ?*anyopaque,
    free: *const fn (?*anyopaque) callconv(.c) void,
    aligned_free: *const fn (?*anyopaque) callconv(.c) void,
    calloc: *const fn (usize, usize) callconv(.c) ?*anyopaque,
    realloc: *const fn (?*anyopaque, usize) callconv(.c) ?*anyopaque,
    aligned_realloc: *const fn (?*anyopaque, usize, usize) callconv(.c) ?*anyopaque,
};
pub const Register = *const fn (*const Callbacks) callconv(.c) void;

var snapshot_fd: c_int = -1;
var backing: ?[]align(std.heap.page_size_min) u8 = null;
var original: Callbacks = undefined;
var pool_return: usize = 0;
var region_size: usize = 0;
var stride: usize = 0;
var used = std.atomic.Value(usize).init(0);
var anonymous_backing = false;

fn isUnlinked(fd: c_int, info: std.posix.Stat) bool {
    if (info.nlink == 0) return true;
    if (@import("builtin").os.tag != .linux) return false;

    // Some FUSE drivers retain nlink=1 after unlink; procfs marks the detached name.
    var descriptor_buffer: [64]u8 = undefined;
    const descriptor = std.fmt.bufPrint(&descriptor_buffer, "/proc/self/fd/{d}", .{fd}) catch return false;
    var target_buffer: [std.fs.max_path_bytes]u8 = undefined;
    const target = std.posix.readlink(descriptor, &target_buffer) catch return false;
    if (!std.mem.endsWith(u8, target, " (deleted)")) return false;
    const named = std.posix.fstatat(std.posix.AT.FDCWD, target, 0) catch |err| return err == error.FileNotFound;
    return named.dev != info.dev or named.ino != info.ino;
}

// The caller supplies a new, unlinked file and the verified IL2CPP pool callsite.
// Install before VM workers start or while paused; the mapping must outlive all pools.
pub export fn metadata_install(fd: c_int, callbacks: *const Callbacks, register: Register, caller: usize, region: usize, capacity: usize) bool {
    return install(fd, callbacks, register, caller, region, capacity, false);
}

pub export fn metadata_install_snapshot(fd: c_int, callbacks: *const Callbacks, register: Register, caller: usize, region: usize, capacity: usize) bool {
    return install(fd, callbacks, register, caller, region, capacity, true);
}

pub export fn metadata_install_anonymous(callbacks: *const Callbacks, register: Register, caller: usize, region: usize, capacity: usize) bool {
    if (backing != null or caller == 0 or region == 0 or region > capacity) return false;
    if (capacity % std.heap.page_size_min != 0) return false;
    const step = std.math.add(usize, region, std.heap.page_size_min - 1) catch return false;
    const memory = std.posix.mmap(null, capacity, std.posix.PROT.READ | std.posix.PROT.WRITE, .{ .TYPE = .PRIVATE, .ANONYMOUS = true }, -1, 0) catch return false;
    anonymous_backing = true;
    configure(memory, callbacks, register, caller, region, step);
    return true;
}

fn install(fd: c_int, callbacks: *const Callbacks, register: Register, caller: usize, region: usize, capacity: usize, snapshot: bool) bool {
    if (backing != null or caller == 0 or region == 0 or region > capacity) return false;
    if (capacity % std.heap.page_size_min != 0) return false;
    const step = std.math.add(usize, region, std.heap.page_size_min - 1) catch return false;
    const info = std.posix.fstat(fd) catch return false;
    if (!std.posix.S.ISREG(info.mode) or info.size < 0 or info.size != capacity or !isUnlinked(fd, info)) return false;
    const owned_fd = if (snapshot) std.posix.dup(fd) catch return false else -1;
    const flags: std.posix.MAP = if (snapshot) .{ .TYPE = .PRIVATE, .ANONYMOUS = true } else .{ .TYPE = .SHARED };
    const memory = std.posix.mmap(null, capacity, std.posix.PROT.READ | std.posix.PROT.WRITE, flags, if (snapshot) -1 else fd, 0) catch {
        if (owned_fd >= 0) std.posix.close(owned_fd);
        return false;
    };
    snapshot_fd = owned_fd;
    configure(memory, callbacks, register, caller, region, step);
    return true;
}

fn configure(memory: []align(std.heap.page_size_min) u8, callbacks: *const Callbacks, register: Register, caller: usize, region: usize, step: usize) void {
    original = callbacks.*;
    pool_return = caller;
    region_size = region;
    stride = step / std.heap.page_size_min * std.heap.page_size_min;
    used.store(0, .monotonic);
    backing = memory;
    var adapted = original;
    adapted.allocate = allocate;
    adapted.free = free;
    adapted.aligned_free = alignedFree;
    adapted.realloc = realloc;
    adapted.aligned_realloc = alignedRealloc;
    register(&adapted);
}

fn reserve(size: usize, caller: usize) ?*anyopaque {
    if (size == region_size and caller == pool_return) {
        const memory = backing.?;
        var offset = used.load(.monotonic);
        while (offset <= memory.len - stride) {
            if (used.cmpxchgWeak(offset, offset + stride, .monotonic, .monotonic)) |next| {
                offset = next;
            } else return @ptrCast(memory.ptr + offset);
        }
    }
    return original.allocate(size);
}

fn allocate(size: usize) callconv(.c) ?*anyopaque {
    return reserve(size, @returnAddress());
}

fn owns(pointer: ?*anyopaque) bool {
    const memory = backing orelse return false;
    const address = @intFromPtr(pointer);
    return address >= @intFromPtr(memory.ptr) and address - @intFromPtr(memory.ptr) < used.load(.monotonic);
}

fn free(pointer: ?*anyopaque) callconv(.c) void {
    if (!owns(pointer)) original.free(pointer);
}

fn alignedFree(pointer: ?*anyopaque) callconv(.c) void {
    if (!owns(pointer)) original.aligned_free(pointer);
}

fn realloc(pointer: ?*anyopaque, size: usize) callconv(.c) ?*anyopaque {
    if (!owns(pointer)) return original.realloc(pointer, size);
    if (size == 0) return null;
    const result = original.allocate(size) orelse return null;
    const length = @min(size, region_size);
    @memcpy(@as([*]u8, @ptrCast(result))[0..length], @as([*]const u8, @ptrCast(pointer))[0..length]);
    return result;
}

fn alignedRealloc(pointer: ?*anyopaque, size: usize, alignment: usize) callconv(.c) ?*anyopaque {
    if (!owns(pointer)) return original.aligned_realloc(pointer, size, alignment);
    if (size == 0) return null;
    const result = original.aligned_allocate(size, alignment) orelse return null;
    const length = @min(size, region_size);
    @memcpy(@as([*]u8, @ptrCast(result))[0..length], @as([*]const u8, @ptrCast(pointer))[0..length]);
    return result;
}

pub export fn metadata_bytes() usize {
    return used.load(.monotonic);
}

pub export fn metadata_anonymous_range(pointer: *?*anyopaque) usize {
    pointer.* = null;
    if (!anonymous_backing) return 0;
    const memory = backing orelse return 0;
    pointer.* = @ptrCast(memory.ptr);
    return used.load(.acquire);
}

pub export fn metadata_anonymous_capacity() usize {
    if (!anonymous_backing) return 0;
    const memory = backing orelse return 0;
    return memory.len;
}

pub export fn metadata_reclaim() bool {
    if (snapshot_fd >= 0 or anonymous_backing) return false;
    const memory = backing orelse return false;
    const length = used.load(.monotonic);
    if (length == 0) return true;
    std.posix.msync(memory[0..length], std.posix.MSF.SYNC) catch return false;
    std.posix.madvise(memory.ptr, length, std.posix.MADV.DONTNEED) catch return false;
    return true;
}

// Pause VM threads for the whole call; remapping would discard concurrent writes.
pub export fn metadata_snapshot() bool {
    if (snapshot_fd < 0) return false;
    const memory = backing orelse return false;
    const length = used.load(.monotonic);
    if (length == 0) return true;
    const scratch = std.heap.page_allocator.alloc(u8, 1024 * 1024) catch return false;
    defer std.heap.page_allocator.free(scratch);
    var offset: usize = 0;
    while (offset < length) {
        const size = @min(scratch.len, length - offset);
        @memcpy(scratch[0..size], memory[offset..][0..size]);
        (std.fs.File{ .handle = snapshot_fd }).pwriteAll(scratch[0..size], offset) catch return false;
        _ = std.posix.mmap(@alignCast(memory.ptr + offset), size, std.posix.PROT.READ | std.posix.PROT.WRITE, .{ .TYPE = .PRIVATE, .FIXED = true }, snapshot_fd, offset) catch return false;
        offset += size;
    }
    return true;
}

const Fixture = struct {
    var installed: ?Callbacks = null;
    var fail_allocation = false;
    const c = @cImport({
        @cInclude("stdlib.h");
    });
    const callbacks = Callbacks{
        .allocate = malloc,
        .aligned_allocate = alignedMalloc,
        .free = c.free,
        .aligned_free = c.free,
        .calloc = c.calloc,
        .realloc = c.realloc,
        .aligned_realloc = alignedResize,
    };

    fn malloc(size: usize) callconv(.c) ?*anyopaque {
        return if (fail_allocation) null else c.malloc(size);
    }

    fn alignedMalloc(size: usize, alignment: usize) callconv(.c) ?*anyopaque {
        if (fail_allocation) return null;
        var result: ?*anyopaque = null;
        return if (c.posix_memalign(&result, alignment, size) == 0) result else null;
    }

    fn alignedResize(pointer: ?*anyopaque, size: usize, _: usize) callconv(.c) ?*anyopaque {
        return c.realloc(pointer, size);
    }

    fn register(callbacks_: *const Callbacks) callconv(.c) void {
        installed = callbacks_.*;
    }

    fn reset() void {
        if (backing) |memory| std.posix.munmap(memory);
        if (snapshot_fd >= 0) std.posix.close(snapshot_fd);
        snapshot_fd = -1;
        backing = null;
        anonymous_backing = false;
        used.store(0, .monotonic);
        installed = null;
        fail_allocation = false;
    }

    fn file(dir: std.fs.Dir, size: usize) !std.fs.File {
        const result = try dir.createFile("metadata", .{ .read = true, .exclusive = true });
        errdefer result.close();
        try dir.deleteFile("metadata");
        try result.setEndPos(size);
        return result;
    }
};

test "anonymous pool preserves metadata and never enables backing operations" {
    defer Fixture.reset();
    try std.testing.expect(!metadata_install_anonymous(&Fixture.callbacks, Fixture.register, 0, 65504, 65536));
    try std.testing.expect(!metadata_install_anonymous(&Fixture.callbacks, Fixture.register, 123, 0, 65536));
    try std.testing.expect(!metadata_install_anonymous(&Fixture.callbacks, Fixture.register, 123, 65504, 65535));
    try std.testing.expect(Fixture.installed == null);
    try std.testing.expect(metadata_install_anonymous(&Fixture.callbacks, Fixture.register, 123, 65504, 65536));
    try std.testing.expect(!metadata_install_anonymous(&Fixture.callbacks, Fixture.register, 123, 65504, 65536));
    const pointer = reserve(65504, 123).?;
    const bytes = @as([*]u8, @ptrCast(pointer))[0..65504];
    for (bytes) |byte| try std.testing.expectEqual(@as(u8, 0), byte);
    @memset(bytes, 0xa7);
    try std.testing.expect(!metadata_reclaim());
    try std.testing.expect(!metadata_snapshot());
    try std.testing.expectEqual(@as(c_int, -1), snapshot_fd);
    Fixture.fail_allocation = true;
    try std.testing.expect(reserve(65504, 123) == null);
    try std.testing.expect(Fixture.installed.?.realloc(pointer, 131072) == null);
    Fixture.fail_allocation = false;
    const overflow = reserve(65504, 123).?;
    defer Fixture.installed.?.free(overflow);
    try std.testing.expect(!owns(overflow));
    const copy = Fixture.installed.?.realloc(pointer, 1024).?;
    defer Fixture.installed.?.free(copy);
    try std.testing.expectEqualSlices(u8, bytes[0..1024], @as([*]const u8, @ptrCast(copy))[0..1024]);
    Fixture.installed.?.free(pointer);
    for (bytes) |byte| try std.testing.expectEqual(@as(u8, 0xa7), byte);
    try std.testing.expectEqual(@as(usize, 65536), metadata_bytes());
}

test "reports anonymous allocation growth separately from reserved capacity" {
    defer Fixture.reset();
    var pointer: ?*anyopaque = @ptrFromInt(1);
    try std.testing.expectEqual(@as(usize, 0), metadata_anonymous_range(&pointer));
    try std.testing.expect(pointer == null);
    try std.testing.expectEqual(@as(usize, 0), metadata_anonymous_capacity());

    const capacity = 3 * 65536;
    try std.testing.expect(metadata_install_anonymous(&Fixture.callbacks, Fixture.register, 123, 65504, capacity));
    try std.testing.expectEqual(@as(usize, capacity), metadata_anonymous_capacity());
    try std.testing.expectEqual(@as(usize, 0), metadata_anonymous_range(&pointer));
    const base = pointer.?;
    for (0..3) |index| {
        const allocation = reserve(65504, 123).?;
        try std.testing.expectEqual(@intFromPtr(base) + index * 65536, @intFromPtr(allocation));
        @memset(@as([*]u8, @ptrCast(allocation))[0..65504], @intCast(index + 1));
        try std.testing.expectEqual((index + 1) * 65536, metadata_anonymous_range(&pointer));
        try std.testing.expectEqual(base, pointer.?);
        try std.testing.expectEqual(@as(usize, capacity), metadata_anonymous_capacity());
    }
    const fallback = reserve(65504, 123).?;
    defer Fixture.installed.?.free(fallback);
    try std.testing.expect(!owns(fallback));
    try std.testing.expectEqual(@as(usize, capacity), metadata_anonymous_range(&pointer));
    for (0..3) |index| {
        const bytes = @as([*]const u8, @ptrCast(base))[index * 65536 ..][0..65504];
        for (bytes) |byte| try std.testing.expectEqual(@as(u8, @intCast(index + 1)), byte);
    }
}

test "rejects unsuitable backing without changing VM callbacks" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    defer Fixture.reset();
    const file = try tmp.dir.createFile("linked (deleted)", .{ .read = true });
    defer file.close();
    try file.setEndPos(65536);
    try std.testing.expect(!metadata_install(file.handle, &Fixture.callbacks, Fixture.register, 123, 65504, 65536));
    try tmp.dir.deleteFile("linked (deleted)");
    try std.testing.expect(!metadata_install(file.handle, &Fixture.callbacks, Fixture.register, 123, 65504, 131072));
    try std.testing.expect(!metadata_install(file.handle, &Fixture.callbacks, Fixture.register, 123, 65504, 65535));
    try std.testing.expect(Fixture.installed == null);
    try std.testing.expect(metadata_install(file.handle, &Fixture.callbacks, Fixture.register, 123, 65504, 65536));
    try std.testing.expect(!metadata_install(file.handle, &Fixture.callbacks, Fixture.register, 123, 65504, 65536));
    var pointer: ?*anyopaque = @ptrFromInt(1);
    try std.testing.expectEqual(@as(usize, 0), metadata_anonymous_range(&pointer));
    try std.testing.expect(pointer == null);
    try std.testing.expectEqual(@as(usize, 0), metadata_anonymous_capacity());
}

test "metadata survives reclamation and realloc failure preserves the source" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    defer Fixture.reset();
    const file = try Fixture.file(tmp.dir, 131072);
    defer file.close();
    try std.testing.expect(metadata_install(file.handle, &Fixture.callbacks, Fixture.register, 123, 65504, 131072));
    const pointer = reserve(65504, 123).?;
    const bytes = @as([*]u8, @ptrCast(pointer))[0..65504];
    for (bytes, 0..) |*byte, i| byte.* = @truncate(i);
    try std.testing.expect(metadata_reclaim());
    for (bytes, 0..) |byte, i| try std.testing.expectEqual(@as(u8, @truncate(i)), byte);
    Fixture.fail_allocation = true;
    try std.testing.expect(Fixture.installed.?.realloc(pointer, 131072) == null);
    try std.testing.expect(Fixture.installed.?.aligned_realloc(pointer, 131072, 256) == null);
    Fixture.fail_allocation = false;
    const copy = Fixture.installed.?.realloc(pointer, 131072).?;
    defer Fixture.installed.?.free(copy);
    try std.testing.expectEqualSlices(u8, bytes, @as([*]u8, @ptrCast(copy))[0..bytes.len]);
    const aligned = Fixture.installed.?.aligned_realloc(pointer, 1024, 256).?;
    defer Fixture.installed.?.aligned_free(aligned);
    try std.testing.expectEqual(@as(usize, 0), @intFromPtr(aligned) % 256);
    try std.testing.expectEqualSlices(u8, bytes[0..1024], @as([*]u8, @ptrCast(aligned))[0..1024]);
    try std.testing.expect(Fixture.installed.?.realloc(pointer, 0) == null);
    Fixture.installed.?.free(pointer);
    Fixture.installed.?.aligned_free(pointer);
    Fixture.installed.?.free(null);
}

test "only matching pool allocations consume backing and exhaustion falls back" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    defer Fixture.reset();
    const file = try Fixture.file(tmp.dir, 65536);
    defer file.close();
    try std.testing.expect(metadata_install(file.handle, &Fixture.callbacks, Fixture.register, 123, 65504, 65536));
    const other_caller = reserve(65504, 456).?;
    const other_size = reserve(256, 123).?;
    defer Fixture.installed.?.free(other_caller);
    defer Fixture.installed.?.free(other_size);
    try std.testing.expectEqual(@as(usize, 0), metadata_bytes());
    try std.testing.expect(owns(reserve(65504, 123)));
    const overflow = reserve(65504, 123).?;
    defer Fixture.installed.?.free(overflow);
    try std.testing.expect(!owns(overflow));
    try std.testing.expectEqual(@as(usize, 65536), metadata_bytes());
}

test "concurrent pool allocations reserve distinct regions" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    defer Fixture.reset();
    const file = try Fixture.file(tmp.dir, 8 * 65536);
    defer file.close();
    try std.testing.expect(metadata_install(file.handle, &Fixture.callbacks, Fixture.register, 123, 65504, 8 * 65536));
    const Worker = struct {
        fn run(result: *?*anyopaque) void {
            result.* = reserve(65504, 123);
        }
    };
    var pointers: [8]?*anyopaque = @splat(null);
    var threads: [8]std.Thread = undefined;
    for (&threads, &pointers) |*thread, *pointer| thread.* = try std.Thread.spawn(.{}, Worker.run, .{pointer});
    for (threads) |thread| thread.join();
    for (pointers, 0..) |pointer, i| {
        try std.testing.expect(owns(pointer));
        for (pointers[0..i]) |previous| try std.testing.expect(previous != pointer);
    }
    try std.testing.expectEqual(@as(usize, 8 * 65536), metadata_bytes());
}

test "repeated snapshots preserve modified pages, new regions and closed caller fd" {
    var tmp = std.testing.tmpDir(.{});
    defer tmp.cleanup();
    defer Fixture.reset();
    const capacity = 40 * 65536;
    const file = try Fixture.file(tmp.dir, capacity);
    var open = true;
    defer if (open) file.close();
    try std.testing.expect(metadata_install_snapshot(file.handle, &Fixture.callbacks, Fixture.register, 123, 65504, capacity));
    try std.testing.expect(!metadata_reclaim());
    file.close();
    open = false;
    var regions: [40][*]u8 = undefined;
    for (regions[0..20], 0..) |*region, i| {
        region.* = @ptrCast(reserve(65504, 123).?);
        @memset(region.*[0..65504], @intCast(i + 1));
    }
    try std.testing.expect(metadata_snapshot());
    for (regions[0..20], 0..) |region, i| {
        for (region[0..65504]) |byte| try std.testing.expectEqual(@as(u8, @intCast(i + 1)), byte);
        @memset(region[0..65504], @intCast(i + 21));
    }
    for (regions[20..], 20..) |*region, i| {
        region.* = @ptrCast(reserve(65504, 123).?);
        @memset(region.*[0..65504], @intCast(i + 21));
    }
    try std.testing.expect(metadata_snapshot());
    for (regions, 0..) |region, i| {
        for (region[0..65504]) |byte| try std.testing.expectEqual(@as(u8, @intCast(i + 21)), byte);
        var stored: [1]u8 = undefined;
        try std.testing.expectEqual(@as(usize, 1), try std.posix.pread(snapshot_fd, &stored, i * 65536));
        try std.testing.expectEqual(@as(u8, @intCast(i + 21)), stored[0]);
    }
}
