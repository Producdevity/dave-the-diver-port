const std = @import("std");
const touchPages = @import("guest_pages").touch;
const builtin = @import("builtin");
const Diagnostic = @import("diagnostics").Scope;
const c = @cImport({
    // Request exported declarations rather than fortified inline wrappers.
    @cUndef("_FORTIFY_SOURCE");
    @cDefine("_FORTIFY_SOURCE", "0");
    @cDefine("_GNU_SOURCE", "1");
    @cInclude("stdio.h");
});

comptime {
    if (builtin.os.tag != .linux or builtin.cpu.arch != .aarch64)
        @compileError("Android FILE translation requires Linux AArch64");
}

pub const File = opaque {};
pub const Arguments = c.va_list;
var standards: [3][152]u8 align(8) = @splat(@splat(0));
pub var standard_input: *File = @ptrCast(&standards[0]);
pub var standard_output: *File = @ptrCast(&standards[1]);
pub var standard_error: *File = @ptrCast(&standards[2]);

// Pre-23 NDK code indexes __sF with a 152-byte stride. These opaque identities
// must be translated before glibc accesses a FILE object.
pub export fn bionic_native_file(stream: *File) ?*c.FILE {
    if (stream == @as(*File, @ptrCast(&standards[0]))) return c.stdin;
    if (stream == @as(*File, @ptrCast(&standards[1]))) return c.stdout;
    if (stream == @as(*File, @ptrCast(&standards[2]))) return c.stderr;
    return @ptrCast(@alignCast(stream));
}

pub export fn bionic_fopen(path: [*:0]const u8, mode: [*:0]const u8) ?*File {
    return @ptrCast(c.fopen(path, mode));
}

pub export fn bionic_fdopen(fd: c_int, mode: [*:0]const u8) ?*File {
    return @ptrCast(c.fdopen(fd, mode));
}

pub export fn bionic_fclose(stream: *File) c_int {
    return c.fclose(bionic_native_file(stream));
}

pub export fn bionic_fflush(stream: ?*File) c_int {
    var diagnostic = beginDiagnostic(stream);
    defer diagnostic.end();
    return c.fflush(if (stream) |file| bionic_native_file(file) else null);
}

pub export fn bionic_fread(buffer: ?*anyopaque, size: usize, count: usize, stream: *File) usize {
    touchPages(buffer, size *| count);
    const native = bionic_native_file(stream);
    const result = c.fread(buffer, size, count, native);
    if (result < count and c.ferror(native) != 0 and std.c._errno().* == @intFromEnum(std.posix.E.FAULT))
        std.debug.print("Guest fread EFAULT buffer={?} size={d} count={d} read={d}\n", .{ buffer, size, count, result });
    return result;
}

pub export fn bionic_fwrite(buffer: ?*const anyopaque, size: usize, count: usize, stream: *File) usize {
    touchPages(buffer, size *| count);
    var diagnostic = beginDiagnostic(stream);
    defer diagnostic.end();
    return c.fwrite(buffer, size, count, bionic_native_file(stream));
}

pub export fn bionic_fseek(stream: *File, offset: c_long, origin: c_int) c_int {
    return c.fseek(bionic_native_file(stream), offset, origin);
}

pub export fn bionic_fseeko(stream: *File, offset: i64, origin: c_int) c_int {
    return c.fseeko(bionic_native_file(stream), offset, origin);
}

pub export fn bionic_ftell(stream: *File) c_long {
    return c.ftell(bionic_native_file(stream));
}

pub export fn bionic_ftello(stream: *File) i64 {
    return c.ftello(bionic_native_file(stream));
}

pub export fn bionic_fileno(stream: *File) c_int {
    return c.fileno(bionic_native_file(stream));
}

pub export fn bionic_feof(stream: *File) c_int {
    return c.feof(bionic_native_file(stream));
}

pub export fn bionic_ferror(stream: *File) c_int {
    return c.ferror(bionic_native_file(stream));
}

pub export fn bionic_clearerr(stream: *File) void {
    c.clearerr(bionic_native_file(stream));
}

pub export fn bionic_fgetc(stream: *File) c_int {
    return c.fgetc(bionic_native_file(stream));
}

pub export fn bionic_fgets(buffer: [*]u8, size: c_int, stream: *File) ?[*:0]u8 {
    return @ptrCast(c.fgets(buffer, size, bionic_native_file(stream)));
}

pub export fn bionic_fputc(value: c_int, stream: *File) c_int {
    var diagnostic = beginDiagnostic(stream);
    defer diagnostic.end();
    return c.fputc(value, bionic_native_file(stream));
}

pub export fn bionic_fputs(value: [*:0]const u8, stream: *File) c_int {
    var diagnostic = beginDiagnostic(stream);
    defer diagnostic.end();
    return c.fputs(value, bionic_native_file(stream));
}

pub export fn bionic_setbuf(stream: *File, buffer: ?[*]u8) void {
    // Android BUFSIZ is 1024; glibc setbuf would assume an 8192-byte buffer.
    _ = c.setvbuf(bionic_native_file(stream), buffer, if (buffer != null) c._IOFBF else c._IONBF, if (buffer != null) 1024 else 0);
}

pub export fn bionic_vfprintf(stream: *File, format: [*:0]const u8, args: Arguments) c_int {
    var diagnostic = beginDiagnostic(stream);
    defer diagnostic.end();
    return c.vfprintf(bionic_native_file(stream), format, args);
}

pub extern fn bionic_fprintf(stream: *File, format: [*:0]const u8, ...) c_int;

pub extern fn bionic_fscanf(stream: *File, format: [*:0]const u8, ...) c_int;

pub export fn bionic_vprintf(format: [*:0]const u8, args: Arguments) c_int {
    return bionic_vfprintf(standard_output, format, args);
}

pub extern fn bionic_printf(format: [*:0]const u8, ...) c_int;

pub export fn bionic_puts(value: [*:0]const u8) c_int {
    var diagnostic = beginDiagnostic(standard_output);
    defer diagnostic.end();
    const stream = bionic_native_file(standard_output);
    c.flockfile(stream);
    defer c.funlockfile(stream);
    if (c.fputs(value, stream) < 0) return c.EOF;
    return c.fputc('\n', stream);
}

fn beginDiagnostic(stream: ?*File) Diagnostic {
    var diagnostic: Diagnostic = .{};
    const native = if (stream) |file| bionic_native_file(file) else null;
    if (native == null or native == c.stderr or native == c.stdout) diagnostic.begin();
    return diagnostic;
}

pub fn lookup(name: []const u8) ?usize {
    if (std.mem.eql(u8, name, "__sF")) return @intFromPtr(&standards);
    if (std.mem.eql(u8, name, "stdin")) return @intFromPtr(&standard_input);
    if (std.mem.eql(u8, name, "stdout")) return @intFromPtr(&standard_output);
    if (std.mem.eql(u8, name, "stderr")) return @intFromPtr(&standard_error);
    inline for (.{ "fopen", "fdopen", "fclose", "fflush", "fread", "fwrite", "fseek", "fseeko", "ftell", "ftello", "fileno", "feof", "ferror", "clearerr", "fgetc", "fgets", "fputc", "fputs", "setbuf", "fprintf", "vfprintf", "fscanf", "printf", "vprintf", "puts" }) |symbol| {
        if (std.mem.eql(u8, name, symbol)) return @intFromPtr(&@field(@This(), "bionic_" ++ symbol));
    }
    return null;
}
