const std = @import("std");
const fs = @import("filesystem");
const c = @cImport({
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("unistd.h");
    @cInclude("stdlib.h");
    @cInclude("fcntl.h");
    @cInclude("sys/stat.h");
    @cInclude("sys/mman.h");
    @cInclude("errno.h");
});
const equal = std.testing.expectEqual;

fn function(comptime T: type, name: []const u8) T {
    return @ptrFromInt(fs.lookup(name) orelse @panic("missing filesystem import"));
}
const Open = *const fn ([*:0]const u8, c_int, ...) callconv(.c) c_int;
const Close = *const fn (c_int) callconv(.c) c_int;
const Metadata = *const fn ([*:0]const u8, *fs.Stat) callconv(.c) c_int;
const Read = *const fn (c_int, [*]u8, usize) callconv(.c) isize;
const Write = *const fn (c_int, [*]const u8, usize) callconv(.c) isize;

const Fixture = struct {
    path: [64]u8 = undefined,
    previous: c_int,

    fn init() !@This() {
        const previous = c.open(".", c.O_RDONLY | c.O_DIRECTORY);
        if (previous < 0) return error.SaveDirectoryFailed;
        errdefer _ = c.close(previous);
        var self = @This(){ .previous = previous };
        const template = "/tmp/dave-filesystem-XXXXXX";
        @memcpy(self.path[0..template.len], template);
        self.path[template.len] = 0;
        if (c.mkdtemp(&self.path) == null) return error.TempDirectoryFailed;
        errdefer _ = c.rmdir(&self.path);
        if (c.chdir(&self.path) != 0) return error.ChangeDirectoryFailed;
        return self;
    }

    fn deinit(self: *@This()) void {
        inline for (.{ "data", "renamed", "hard", "symbolic" }) |name| _ = c.unlink(name);
        _ = c.rmdir("folder");
        std.debug.assert(c.fchdir(self.previous) == 0);
        std.debug.assert(c.close(self.previous) == 0);
        std.debug.assert(c.rmdir(&self.path) == 0);
    }
};

fn createFile() !c_int {
    const fd = function(Open, "open")("data", c.O_CREAT | c.O_EXCL | c.O_RDWR | c.O_CLOEXEC, @as(c.mode_t, 0o600));
    if (fd < 0) return error.OpenFailed;
    errdefer _ = function(Close, "close")(fd);
    try equal(7, function(Write, "write")(fd, "payload", 7));
    return fd;
}

test "metadata preserves large offsets, permissions and post-2038 timestamps" {
    var fixture = try Fixture.init();
    defer fixture.deinit();
    const fd = try createFile();
    defer _ = function(Close, "close")(fd);
    const truncate = function(*const fn (c_int, i64) callconv(.c) c_int, "ftruncate");
    const metadata = function(*const fn (c_int, *fs.Stat) callconv(.c) c_int, "fstat");
    const length: i64 = 0x100000000 + 17;
    try equal(0, truncate(fd, length));
    try equal(0, function(*const fn (c_int, u32) callconv(.c) c_int, "fchmod")(fd, 0o640));
    const times = [_]fs.Timespec{ .{ .tv_sec = 2200000000, .tv_nsec = 123456789 }, .{ .tv_sec = 2200000001, .tv_nsec = 987654321 } };
    try equal(0, function(*const fn (c_int, [*]const fs.Timespec) callconv(.c) c_int, "futimens")(fd, &times));
    var value: fs.Stat = undefined;
    try equal(0, metadata(fd, &value));
    try equal(length, value.st_size);
    try equal(0o640, value.st_mode & 0o777);
    try equal(times[1].tv_sec, value.st_mtim.tv_sec);
    try equal(times[1].tv_nsec, value.st_mtim.tv_nsec);
    const seek = function(*const fn (c_int, i64, c_int) callconv(.c) i64, "lseek64");
    try equal(length - 1, seek(fd, -1, c.SEEK_END));
    try equal(1, function(Write, "write")(fd, "z", 1));
    try equal(length - 1, seek(fd, -1, c.SEEK_END));
    var byte: [1]u8 = undefined;
    try equal(1, function(Read, "read")(fd, &byte, 1));
    try equal('z', byte[0]);
    try equal(-1, metadata(-1, &value));
    try equal(c.EBADF, std.c._errno().*);
}

test "links, rename and directory entries retain kernel semantics" {
    var fixture = try Fixture.init();
    defer fixture.deinit();
    const fd = try createFile();
    defer _ = function(Close, "close")(fd);
    const pair = *const fn ([*:0]const u8, [*:0]const u8) callconv(.c) c_int;
    try equal(0, function(pair, "link")("data", "hard"));
    try equal(0, function(pair, "symlink")("data", "symbolic"));
    var original: fs.Stat = undefined;
    var link: fs.Stat = undefined;
    try equal(0, function(Metadata, "stat")("data", &original));
    try equal(2, original.st_nlink);
    try equal(0, function(Metadata, "lstat")("symbolic", &link));
    try equal(@as(u32, c.S_IFLNK), link.st_mode & c.S_IFMT);
    var target: [8]u8 = @splat(0xaa);
    try equal(4, function(*const fn ([*:0]const u8, [*]u8, usize) callconv(.c) isize, "readlink")("symbolic", &target, target.len));
    try equal(0xaa, target[4]);
    try equal(0, function(pair, "rename")("data", "renamed"));
    try equal(-1, function(Metadata, "stat")("symbolic", &link));
    try equal(c.ENOENT, std.c._errno().*);
    try equal(0, function(Metadata, "stat")("hard", &link));
    try equal(original.st_ino, link.st_ino);
    const directory = function(*const fn ([*:0]const u8) callconv(.c) ?*fs.Directory, "opendir")(".") orelse return error.OpenDirectoryFailed;
    defer _ = function(*const fn (*fs.Directory) callconv(.c) c_int, "closedir")(directory);
    var found = false;
    std.c._errno().* = 0;
    while (function(*const fn (*fs.Directory) callconv(.c) ?*fs.Dirent, "readdir")(directory)) |entry| {
        if (std.mem.eql(u8, std.mem.sliceTo(&entry.d_name, 0), "renamed")) {
            found = true;
            try equal(original.st_ino, entry.d_ino);
        }
    }
    try equal(0, std.c._errno().*);
    try std.testing.expect(found);
}

test "descriptor flags, locks and filesystem capacity use verified layouts" {
    var fixture = try Fixture.init();
    defer fixture.deinit();
    const fd = try createFile();
    defer _ = function(Close, "close")(fd);
    const control = function(*const fn (c_int, c_int, ...) callconv(.c) c_int, "fcntl");
    try equal(c.FD_CLOEXEC, control(fd, c.F_GETFD));
    var lock = fs.Flock{ .l_type = c.F_WRLCK, .l_whence = c.SEEK_SET, .l_start = 0, .l_len = 0, .l_pid = 0 };
    try equal(0, control(fd, c.F_SETLK, &lock));
    lock.l_type = c.F_UNLCK;
    try equal(0, control(fd, c.F_SETLK, &lock));
    var capacity: fs.Statfs = undefined;
    try equal(0, function(*const fn ([*:0]const u8, *fs.Statfs) callconv(.c) c_int, "statfs")(".", &capacity));
    try std.testing.expect(capacity.f_bsize > 0 and capacity.f_blocks > 0);
    try std.testing.expect(capacity.f_bavail <= capacity.f_blocks);
}

test "private file mappings preserve the original file" {
    var fixture = try Fixture.init();
    defer fixture.deinit();
    const fd = try createFile();
    defer _ = function(Close, "close")(fd);
    const map = function(*const fn (?*anyopaque, usize, c_int, c_int, c_int, i64) callconv(.c) ?*anyopaque, "mmap");
    const pointer = map(null, 4096, c.PROT_READ | c.PROT_WRITE, c.MAP_PRIVATE, fd, 0);
    try std.testing.expect(@intFromPtr(pointer) != std.math.maxInt(usize));
    defer _ = function(*const fn (?*anyopaque, usize) callconv(.c) c_int, "munmap")(pointer, 4096);
    const bytes: [*]u8 = @ptrCast(pointer.?);
    try std.testing.expectEqualStrings("payload", bytes[0..7]);
    bytes[0] = 'X';
    try equal(0, function(*const fn (c_int, i64, c_int) callconv(.c) i64, "lseek")(fd, 0, c.SEEK_SET));
    var original: [7]u8 = undefined;
    try equal(7, function(Read, "read")(fd, &original, original.len));
    try std.testing.expectEqualStrings("payload", &original);
}
