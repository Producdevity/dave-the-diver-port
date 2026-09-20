const std = @import("std");
const io = @import("stdio");
const c = @cImport({
    @cInclude("stdlib.h");
    @cInclude("unistd.h");
});
const equal = std.testing.expectEqual;

fn temporary() !*io.File {
    var path = "/tmp/dave-stdio-XXXXXX".*;
    const fd = c.mkstemp(&path);
    if (fd < 0) return error.TempFileFailed;
    defer _ = c.unlink(&path);
    return io.bionic_fdopen(fd, "w+") orelse {
        _ = c.close(fd);
        return error.OpenStreamFailed;
    };
}

test "legacy and modern standard stream identities map to host descriptors" {
    const legacy = io.lookup("__sF").?;
    inline for (.{ "stdin", "stdout", "stderr" }, 0..) |name, i| {
        const slot: **io.File = @ptrFromInt(io.lookup(name).?);
        try equal(@as(c_int, @intCast(i)), io.bionic_fileno(slot.*));
        try equal(@as(c_int, @intCast(i)), io.bionic_fileno(@ptrFromInt(legacy + i * 152)));
    }
    try equal(null, io.lookup("unhandled_stdio_api"));
}

test "Android setbuf respects caller buffer and element counts" {
    var buffer: [1088]u8 = @splat(0xa5);
    const file = try temporary();
    defer _ = io.bionic_fclose(file);
    io.bionic_setbuf(file, &buffer);
    const payload: [5000]u8 = @splat('x');
    try equal(2500, io.bionic_fwrite(&payload, 2, 2500, file));
    try equal(0, io.bionic_fflush(null));
    for (buffer[1024..]) |byte| try equal(0xa5, byte);
    try equal(5000, io.bionic_ftello(file));
    try equal(0, io.bionic_fseek(file, -5, 2));
    var read: [8]u8 = @splat(0);
    try equal(2, io.bionic_fread(&read, 2, 4, file));
    try std.testing.expect(io.bionic_feof(file) != 0);
    try std.testing.expectEqualStrings("xxxxx", read[0..5]);
    io.bionic_clearerr(file);
    try equal(0, io.bionic_feof(file));
    try equal(0, io.bionic_ferror(file));
}

test "formatted streams and reassigned stdout use guest stream identity" {
    const file = try temporary();
    defer _ = io.bionic_fclose(file);
    const old = io.standard_output;
    io.standard_output = file;
    defer io.standard_output = old;
    try equal(6, io.bionic_printf("%d %.1f", @as(c_int, 42), @as(f64, 1.5)));
    try std.testing.expect(io.bionic_puts(" done") >= 0);
    try equal(0, io.bionic_fseek(file, 0, 0));
    var number: c_int = 0;
    var decimal: f64 = 0;
    try equal(2, io.bionic_fscanf(file, "%d %lf", &number, &decimal));
    try equal(42, number);
    try equal(1.5, decimal);
    var line: [32]u8 = undefined;
    const result = io.bionic_fgets(&line, line.len, file) orelse return error.ReadFailed;
    try std.testing.expectEqualStrings(" done\n", std.mem.span(result));
}

test "write failure sets stream error and clearerr resets it" {
    const file = io.bionic_fopen("/dev/null", "r") orelse return error.OpenStreamFailed;
    defer _ = io.bionic_fclose(file);
    try equal(-1, io.bionic_fputc('x', file));
    try std.testing.expect(io.bionic_ferror(file) != 0);
    io.bionic_clearerr(file);
    try equal(0, io.bionic_ferror(file));
    try equal(-1, io.bionic_fgetc(file));
    try std.testing.expect(io.bionic_feof(file) != 0);
}
