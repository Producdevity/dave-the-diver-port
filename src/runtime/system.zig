const std = @import("std");
const c = @cImport({
    @cUndef("_FORTIFY_SOURCE");
    @cDefine("_FORTIFY_SOURCE", "0");
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("unistd.h");
    @cInclude("stdlib.h");
    @cInclude("sched.h");
    @cInclude("sys/resource.h");
    @cInclude("sys/utsname.h");
    @cInclude("sys/auxv.h");
    @cInclude("sys/syscall.h");
    @cInclude("errno.h");
});

pub const Utsname = c.struct_utsname;
comptime {
    if (@import("builtin").cpu.arch != .aarch64 or @import("builtin").os.tag != .linux)
        @compileError("System query forwarding requires Linux AArch64");
    std.debug.assert(@sizeOf(Utsname) == 390 and @alignOf(Utsname) == 1);
    for (.{ "sysname", "nodename", "release", "version", "machine", "domainname" }, 0..) |name, i| {
        std.debug.assert(@offsetOf(Utsname, name) == i * 65);
    }
    std.debug.assert(@sizeOf(c.pid_t) == 4 and @sizeOf(c.uid_t) == 4 and @sizeOf(c.gid_t) == 4);
    std.debug.assert(c.PRIO_PROCESS == 0 and c.PRIO_PGRP == 1 and c.PRIO_USER == 2);
}

pub export fn bionic_sysconf(name: c_int) c_long {
    // Android IDs used by the original Unity/IL2CPP binaries differ from glibc.
    const native: c_int = switch (name) {
        0x27, 0x28 => c._SC_PAGESIZE,
        0x61 => c._SC_NPROCESSORS_ONLN,
        else => {
            std.c._errno().* = c.EINVAL;
            return -1;
        },
    };
    return c.sysconf(native);
}

pub export fn bionic_gettid() c_int {
    // gettid's glibc symbol is newer than the supported glibc 2.17 baseline.
    return @intCast(c.syscall(c.SYS_gettid));
}

pub fn lookup(name: []const u8) ?usize {
    if (std.mem.eql(u8, name, "environ")) return @intFromPtr(&c.environ);
    if (std.mem.eql(u8, name, "sysconf")) return @intFromPtr(&bionic_sysconf);
    if (std.mem.eql(u8, name, "gettid")) return @intFromPtr(&bionic_gettid);
    inline for (.{ "getpid", "getuid", "geteuid", "getegid", "getenv", "setenv", "unsetenv", "sched_yield", "getpriority", "setpriority", "getauxval", "uname", "gethostname", "isatty" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(c, symbol));
    }
    return null;
}
