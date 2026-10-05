const std = @import("std");
const page = 4096;
const Record = struct { address: usize, offset: u64, flags: u32 };
const Pack = struct {
    bytes: []u8,
    count: usize,
    source_size: u64,
    fn init(bytes: []u8) !Pack {
        if (bytes.len < 96 or !std.mem.eql(u8, bytes[0..8], "DVPAGE01") or read(u32, bytes, 12) != page) return error.InvalidPagePack;
        const count = read(u32, bytes, 8);
        if (count == 0 or count > 16384) return error.InvalidPageCount;
        const start = std.mem.alignForward(usize, 96 + count * 24, page);
        if (bytes.len != start + count * page) return error.InvalidPageSize;
        var digest: [32]u8 = undefined;
        std.crypto.hash.sha2.Sha256.hash(bytes[96..], &digest, .{});
        if (!std.mem.eql(u8, &digest, bytes[56..88])) return error.InvalidPageDigest;
        const self = Pack{ .bytes = bytes, .count = count, .source_size = read(u64, bytes, 16) };
        var seen = std.AutoHashMap(usize, void).init(std.heap.page_allocator);
        defer seen.deinit();
        for (0..count) |i| {
            const r = self.record(i);
            if (r.address % page != 0 or r.offset != start + i * page or (r.flags != 4 and r.flags != 5) or read(u32, bytes, 96 + i * 24 + 20) != 0) return error.InvalidPageRecord;
            if ((try seen.getOrPut(r.address)).found_existing) return error.DuplicatePage;
        }
        return self;
    }
    fn record(self: Pack, index: usize) Record {
        const offset = 96 + index * 24;
        return .{ .address = @intCast(read(u64, self.bytes, offset)), .offset = read(u64, self.bytes, offset + 8), .flags = read(u32, self.bytes, offset + 16) };
    }
};
fn read(comptime T: type, bytes: []const u8, offset: usize) T {
    return std.mem.readInt(T, bytes[offset..][0..@sizeOf(T)], .little);
}
fn open(name: []const u8) !?struct { file: std.fs.File, pack: Pack } {
    const directory = std.posix.getenv("DAVE_PAGE_PACK_DIRECTORY") orelse return null;
    var path: [4096]u8 = undefined;
    const value = try std.fmt.bufPrint(&path, "{s}/{s}.pages", .{ directory, name });
    var file = try std.fs.cwd().openFile(value, .{});
    errdefer file.close();
    const bytes = try file.readToEndAlloc(std.heap.page_allocator, 64 * 1024 * 1024);
    errdefer std.heap.page_allocator.free(bytes);
    return .{ .file = file, .pack = try Pack.init(bytes) };
}
fn residentMode() bool {
    return std.posix.getenv("DAVE_PAGE_PACK_RESIDENT") != null;
}
fn retainPage(flags: u32) bool {
    const mode = std.posix.getenv("DAVE_PAGE_PACK_RESIDENT") orelse return false;
    if (std.mem.eql(u8, mode, "1")) return true;
    if (std.mem.eql(u8, mode, "code")) return flags == 5;
    std.posix.exit(91);
}
fn map(pack: Pack, fd: std.posix.fd_t, mapping: []align(std.heap.page_size_min) u8, protection: u32) !void {
    if (residentMode() and pack.count > 2048) return error.ResidentPageBudget;
    for (0..pack.count) |i| {
        const r = pack.record(i);
        const keep = retainPage(r.flags);
        const writable = if (keep) protection | std.posix.PROT.WRITE else protection;
        const selected = std.posix.mmap(@alignCast(mapping.ptr + r.address), page, writable, .{ .TYPE = .PRIVATE, .FIXED = true }, fd, r.offset) catch |err| {
            std.debug.print("Page pack mmap failed page={d} address=0x{x} offset={d} fd={d} error={s}\n", .{ i, @intFromPtr(mapping.ptr) + r.address, r.offset, fd, @errorName(err) });
            return err;
        };
        if (keep) {
            const p: *volatile u8 = @ptrCast(selected.ptr);
            const same = p.*;
            p.* = same;
            try std.posix.mprotect(selected, protection);
            const expected = pack.bytes[@intCast(r.offset)..][0..page];
            if (!std.mem.eql(u8, selected, expected)) return error.ResidentPageBytesChanged;
        }
    }
}
pub fn applyImages(set: anytype) !void {
    if (std.posix.getenv("DAVE_PAGE_PACK_DIRECTORY") == null) return;
    for (set.entries.items) |entry| {
        const name = std.fs.path.basename(entry.path);
        if (!std.mem.eql(u8, name, "libunity.so") and !std.mem.eql(u8, name, "libil2cpp.so")) continue;
        std.debug.print("Page pack opening {s}\n", .{name});
        var item = (try open(name)).?;
        std.debug.print("Page pack validated {s} pages={d}\n", .{ name, item.pack.count });
        defer item.file.close();
        defer std.heap.page_allocator.free(item.pack.bytes);
        const source = try std.fs.cwd().openFile(entry.path, .{});
        defer source.close();
        if (@as(u64, @intCast((try std.posix.fstat(source.handle)).size)) != item.pack.source_size) return error.PageSourceSizeMismatch;
        const image = &(entry.image.?);
        if (image.linked) return error.ImageAlreadyLinked;
        for (0..item.pack.count) |i| {
            const r = item.pack.record(i);
            var valid = false;
            for (image.headers[0..image.header_count]) |s| {
                if (s.p_type == std.elf.PT_LOAD and s.p_flags == r.flags and r.address >= s.p_vaddr and r.address - s.p_vaddr <= s.p_filesz and page <= s.p_filesz - (r.address - s.p_vaddr)) valid = true;
            }
            if (!valid) return error.PageOutsideReadOnlySegment;
            if (residentMode() and !std.mem.eql(u8, image.mapping[r.address..][0..page], item.pack.bytes[@intCast(r.offset)..][0..page])) return error.PageSourceBytesMismatch;
        }
        try map(item.pack, item.file.handle, image.mapping, std.posix.PROT.READ | std.posix.PROT.WRITE);
        std.debug.print("Page pack mapped library={s} pages={d} bytes={d} pinned=0 private_cow={d}\n", .{ name, item.pack.count, item.pack.count * page, @intFromBool(residentMode()) });
    }
}
pub export fn dave_packed_metadata(address: ?*anyopaque, length: usize, fd: c_int) void {
    metadata(address, length, fd) catch |err| {
        std.debug.print("Metadata page pack failed: {s}\n", .{@errorName(err)});
        std.posix.exit(91);
    };
}
fn metadata(address: ?*anyopaque, length: usize, fd: c_int) !void {
    if (std.posix.getenv("DAVE_PAGE_PACK_DIRECTORY") == null or address == null) return;
    var fdpath: [80]u8 = undefined;
    const path = try std.fmt.bufPrint(&fdpath, "/proc/self/fd/{d}", .{fd});
    var target: [4096]u8 = undefined;
    const name = try std.posix.readlink(path, &target);
    if (!std.mem.endsWith(u8, name, "/global-metadata.dat")) return;
    var item = (try open("global-metadata.dat")).?;
    defer item.file.close();
    defer std.heap.page_allocator.free(item.pack.bytes);
    if (@as(u64, @intCast((try std.posix.fstat(fd)).size)) != item.pack.source_size or length < item.pack.source_size) return error.MetadataSourceSizeMismatch;
    for (0..item.pack.count) |i| {
        const r = item.pack.record(i);
        if (r.flags != 4 or r.address > length or page > length - r.address) return error.InvalidMetadataPage;
    }
    const mapping: []align(std.heap.page_size_min) u8 = @as([*]align(std.heap.page_size_min) u8, @ptrCast(@alignCast(address.?)))[0..length];
    if (residentMode()) for (0..item.pack.count) |i| {
        const r = item.pack.record(i);
        if (!std.mem.eql(u8, mapping[r.address..][0..page], item.pack.bytes[@intCast(r.offset)..][0..page])) return error.MetadataSourceBytesMismatch;
    };
    try map(item.pack, item.file.handle, mapping, std.posix.PROT.READ);
    std.debug.print("Page pack mapped metadata pages={d} bytes={d} pinned=0 private_cow={d}\n", .{ item.pack.count, item.pack.count * page, @intFromBool(residentMode()) });
}
fn fixture(count: usize) ![]u8 {
    const bytes = try std.testing.allocator.alloc(u8, page + count * page);
    @memset(bytes, 0);
    @memcpy(bytes[0..8], "DVPAGE01");
    std.mem.writeInt(u32, bytes[8..12], @intCast(count), .little);
    std.mem.writeInt(u32, bytes[12..16], page, .little);
    std.mem.writeInt(u64, bytes[16..24], count * page, .little);
    for (0..count) |i| {
        std.mem.writeInt(u64, bytes[96 + i * 24 ..][0..8], i * page, .little);
        std.mem.writeInt(u64, bytes[104 + i * 24 ..][0..8], page + i * page, .little);
        std.mem.writeInt(u32, bytes[112 + i * 24 ..][0..4], 4, .little);
        @memset(bytes[page + i * page ..][0..page], @intCast(i + 1));
    }
    sign(bytes);
    return bytes;
}
fn sign(bytes: []u8) void {
    var digest: [32]u8 = undefined;
    std.crypto.hash.sha2.Sha256.hash(bytes[96..], &digest, .{});
    @memcpy(bytes[56..88], &digest);
}
test "rejects corrupt records and digest before mapping" {
    const b = try fixture(2);
    defer std.testing.allocator.free(b);
    _ = try Pack.init(b);
    var oversized: [96]u8 = b[0..96].*;
    std.mem.writeInt(u32, oversized[8..12], 16385, .little);
    try std.testing.expectError(error.InvalidPageCount, Pack.init(&oversized));
    b[page] ^= 1;
    try std.testing.expectError(error.InvalidPageDigest, Pack.init(b));
    b[page] ^= 1;
    std.mem.writeInt(u32, b[112..116], 6, .little);
    sign(b);
    try std.testing.expectError(error.InvalidPageRecord, Pack.init(b));
    std.mem.writeInt(u32, b[112..116], 4, .little);
    std.mem.writeInt(u64, b[120..128], 0, .little);
    sign(b);
    try std.testing.expectError(error.DuplicatePage, Pack.init(b));
    try std.testing.expectError(error.InvalidPageSize, Pack.init(b[0 .. b.len - 1]));
}
test "file-backed pages preserve addresses and unselected mappings" {
    var dir = std.testing.tmpDir(.{});
    defer dir.cleanup();
    var file = try dir.dir.createFile("pack", .{ .read = true });
    defer file.close();
    const bytes = try fixture(1);
    defer std.testing.allocator.free(bytes);
    try file.writeAll(bytes);
    const pack = try Pack.init(bytes);
    const memory = try std.posix.mmap(null, page * 2, std.posix.PROT.READ | std.posix.PROT.WRITE, .{ .TYPE = .PRIVATE, .ANONYMOUS = true }, -1, 0);
    defer std.posix.munmap(memory);
    @memset(memory, 17);
    const address = @intFromPtr(memory.ptr);
    try map(pack, file.handle, memory, std.posix.PROT.READ | std.posix.PROT.WRITE);
    try std.testing.expectEqual(address, @intFromPtr(memory.ptr));
    for (memory[0..page]) |x| try std.testing.expectEqual(@as(u8, 1), x);
    for (memory[page..]) |x| try std.testing.expectEqual(@as(u8, 17), x);
    memory[0] = 42;
    var original: [1]u8 = undefined;
    _ = try file.preadAll(&original, page);
    try std.testing.expectEqual(@as(u8, 1), original[0]);
}
