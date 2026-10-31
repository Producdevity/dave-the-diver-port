const std = @import("std");
const touchPages = @import("guest_pages").touch;
const c = @cImport({
    @cUndef("_FORTIFY_SOURCE");
    @cDefine("_FORTIFY_SOURCE", "0");
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("unistd.h");
    @cInclude("fcntl.h");
    @cInclude("stdio.h");
    @cInclude("stdlib.h");
    @cInclude("dirent.h");
    @cInclude("utime.h");
    @cInclude("sys/stat.h");
    @cInclude("sys/vfs.h");
    @cInclude("sys/file.h");
    @cInclude("sys/time.h");
    @cInclude("sys/sendfile.h");
    @cInclude("sys/mman.h");
});

pub const Stat = c.struct_stat;
pub const Statfs = c.struct_statfs;
pub const Dirent = c.struct_dirent;
pub const Directory = c.DIR;
pub const Timespec = c.struct_timespec;
pub const Flock = c.struct_flock;

fn layout(comptime T: type, comptime size: usize, comptime fields: anytype) void {
    if (@sizeOf(T) != size or @alignOf(T) != 8) @compileError("Unsupported Android filesystem ABI layout");
    inline for (std.meta.fields(@TypeOf(fields))) |field| {
        if (@offsetOf(T, field.name) != @field(fields, field.name))
            @compileError("Unsupported Android filesystem ABI field: " ++ field.name);
    }
}

comptime {
    if (@import("builtin").cpu.arch != .aarch64 or @import("builtin").os.tag != .linux)
        @compileError("Filesystem forwarding requires Linux AArch64");
    layout(Stat, 128, .{ .st_dev = 0, .st_ino = 8, .st_mode = 16, .st_nlink = 20, .st_uid = 24, .st_gid = 28, .st_rdev = 32, .st_size = 48, .st_blksize = 56, .st_blocks = 64, .st_atim = 72, .st_mtim = 88, .st_ctim = 104 });
    layout(Statfs, 120, .{ .f_type = 0, .f_bsize = 8, .f_blocks = 16, .f_bfree = 24, .f_bavail = 32, .f_files = 40, .f_ffree = 48, .f_fsid = 56, .f_namelen = 64, .f_frsize = 72, .f_flags = 80 });
    layout(Dirent, 280, .{ .d_ino = 0, .d_off = 8, .d_reclen = 16, .d_type = 18, .d_name = 19 });
    layout(Flock, 32, .{ .l_type = 0, .l_whence = 2, .l_start = 8, .l_len = 16, .l_pid = 24 });
    layout(Timespec, 16, .{ .tv_sec = 0, .tv_nsec = 8 });
    layout(c.struct_timeval, 16, .{ .tv_sec = 0, .tv_usec = 8 });
    layout(c.struct_utimbuf, 16, .{ .actime = 0, .modtime = 8 });
    std.debug.assert(@sizeOf(c.off_t) == 8 and @sizeOf(c.mode_t) == 4);
    std.debug.assert(c.O_CREAT == 0x40 and c.O_EXCL == 0x80 and c.O_TRUNC == 0x200 and c.O_APPEND == 0x400);
    std.debug.assert(c.O_NONBLOCK == 0x800 and c.O_DIRECTORY == 0x4000 and c.O_NOFOLLOW == 0x8000 and c.O_CLOEXEC == 0x80000);
    std.debug.assert(c.MAP_SHARED == 1 and c.MAP_PRIVATE == 2 and c.MAP_ANONYMOUS == 0x20);
}

fn guestRead(fd: c_int, buffer: ?*anyopaque, count: usize) callconv(.c) isize {
    touchPages(buffer, count);
    const result = c.read(fd, buffer, count);
    if (result < 0 and std.c._errno().* == @intFromEnum(std.posix.E.FAULT))
        std.debug.print("Guest read EFAULT fd={d} buffer={?} count={d}\n", .{ fd, buffer, count });
    return result;
}

fn guestWrite(fd: c_int, buffer: ?*const anyopaque, count: usize) callconv(.c) isize {
    touchPages(buffer, count);
    return c.write(fd, buffer, count);
}

// Android and glibc share these AArch64 kernel layouts. DIR remains host-owned
// and opaque; only the verified dirent layout crosses the guest boundary.
pub fn lookup(name: []const u8) ?usize {
    if (std.mem.eql(u8, name, "read")) return @intFromPtr(&guestRead);
    if (std.mem.eql(u8, name, "write")) return @intFromPtr(&guestWrite);
    inline for (.{
        "open",     "read",        "write",   "close",    "dup",      "dup2",     "lseek",    "lseek64",
        "truncate", "ftruncate",   "chmod",   "fchmod",   "access",   "mkdir",    "rmdir",    "unlink",
        "rename",   "remove",      "symlink", "link",     "readlink", "getcwd",   "realpath", "stat",
        "lstat",    "fstat",       "statfs",  "opendir",  "readdir",  "closedir", "fcntl",    "flock",
        "sendfile", "utime",       "utimes",  "futimens", "pipe",     "mmap",     "munmap",   "mprotect",
        "madvise",  "getpagesize",
    }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(c, symbol));
    }
    return null;
}
