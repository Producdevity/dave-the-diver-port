const std = @import("std");
const dl = @import("dlfcn");
const threads = @import("threads");
const libc = @import("libc");
const filesystem = @import("filesystem");
const c = @cImport({
    @cInclude("stdlib.h");
});
const allocator = std.heap.page_allocator;
const ManagedLookup = *const fn ([*:0]const u8) callconv(.c) ?*anyopaque;
var render_libraries: *dl.libraries.Set = undefined;
var render_il2cpp: *dl.libraries.Entry = undefined;
var managed_symbols: @import("symbol_cache.zig").Cache(128, 64) = .{};
var graphics_lookup: ?*const fn ([*:0]const u8) callconv(.c) ?*anyopaque = null;
var managed_memory_operation: ?*const fn (c_int, ?*anyopaque, usize, c_int, c_int, c_int, i64, *isize) callconv(.c) bool = null;
extern fn guest_mmap(?*anyopaque, usize, c_int, c_int, c_int, i64) ?*anyopaque;
extern fn guest_madvise(?*anyopaque, usize, c_int) c_int;
extern fn guest_syscall(c_long, c_long, c_long, c_long, c_long, c_long, c_long) c_long;
extern fn guest_mprotect(?*anyopaque, usize, c_int) c_int;
extern fn guest_munmap(?*anyopaque, usize) c_int;
extern fn guest_tls_initialize() c_int;

pub export fn dave_heap_memory_operation(operation: c_int, address: ?*anyopaque, length: usize, protection: c_int, flags: c_int, fd: c_int, offset: i64, result: *isize) c_int {
    const call = managed_memory_operation orelse return 0;
    return if (call(operation, address, length, protection, flags, fd, offset, result)) 1 else 0;
}

fn managedSymbol(name: [*:0]const u8) callconv(.c) ?*anyopaque {
    const address = managed_symbols.resolve(std.mem.span(name), {}, resolveManagedSymbol);
    return if (address) |value| @ptrFromInt(value) else null;
}
fn resolveManagedSymbol(_: void, name: [:0]const u8) ?usize {
    return render_libraries.symbol(render_il2cpp, name) catch null;
}
fn managedReady(_: u32) callconv(.c) void {}

fn lookup(_: ?*anyopaque, name: [:0]const u8) ?usize {
    if (std.mem.eql(u8, name, "mmap")) return @intFromPtr(&guest_mmap);
    if (std.mem.eql(u8, name, "madvise")) return @intFromPtr(&guest_madvise);
    if (std.mem.eql(u8, name, "syscall")) return @intFromPtr(&guest_syscall);
    if (std.mem.eql(u8, name, "mprotect")) return @intFromPtr(&guest_mprotect);
    if (std.mem.eql(u8, name, "munmap")) return @intFromPtr(&guest_munmap);
    if (graphics_lookup) |find| {
        if (find(name)) |address| return @intFromPtr(address);
    }
    if (@import("media.zig").lookup(name)) |address| return address;
    if (dl.lookup(name)) |address| return address;
    if (threads.lookup(name)) |address| return address;
    if (libc.lookup(name)) |address| return address;
    if (@import("socket").lookup(name)) |address| return address;
    if (@import("netdb").lookup(name)) |address| return address;
    if (@import("log").lookup(name)) |address| return address;
    if (@import("jump").lookup(name)) |address| return address;
    if (@import("multibyte").lookup(name)) |address| return address;
    if (@import("locale").lookup(name)) |address| return address;
    if (@import("system").lookup(name)) |address| return address;
    if (@import("semaphore").lookup(name)) |address| return address;
    if (@import("time").lookup(name)) |address| return address;
    if (@import("stdio").lookup(name)) |address| return address;
    if (filesystem.lookup(name)) |address| return address;
    if (@import("sensors.zig").lookup(name)) |address| return address;
    if (@import("zlib").lookup(name)) |address| return address;
    inline for (.{ @import("sync"), @import("signals"), @import("looper") }) |module| {
        inline for (comptime std.meta.declarations(module)) |decl| {
            const item = @field(module, decl.name);
            if (@typeInfo(@TypeOf(item)) == .@"fn") {
                const exported = if (comptime std.mem.startsWith(u8, decl.name, "bionic_")) decl.name[7..] else decl.name;
                if (std.mem.eql(u8, name, exported)) return @intFromPtr(&item);
            }
        }
    }
    return @import("unsupported.zig").lookup(name);
}

pub fn run(data_directory: []const u8) !void {
    if (guest_tls_initialize() != 1) return error.UnsupportedGuestTls;
    threads.configureGuestTls(initializeThread);
    const library_directory = try std.fs.path.join(allocator, &.{ data_directory, "lib/arm64-v8a" });
    defer allocator.free(library_directory);
    const assets = try std.fs.path.joinZ(allocator, &.{ data_directory, "assets" });
    defer allocator.free(assets);
    if (c.setenv("DAVE_ASSET_ROOT", assets, 1) != 0) return error.AssetEnvironment;
    // Mono's managed collator made Unity's startup input binding resolution freeze for ~11 s on
    // Cortex-A55 cores; IL2CPP's native comparison is ordinal with case folding.
    if (c.setenv("MONO_DISABLE_MANAGED_COLLATION", "yes", 0) != 0) return error.CollationEnvironment;
    const set = try dl.libraries.Set.create(allocator, .{ .lookup = lookup }, &.{ "libc.so", "libm.so", "libdl.so", "liblog.so", "libandroid.so", "libz.so", "libEGL.so", "libGLESv2.so", "libmediandk.so" });
    for ([_][]const u8{ "libmain.so", "libil2cpp.so", "libunity.so" }) |name| {
        const path = try std.fs.path.join(allocator, &.{ library_directory, name });
        defer allocator.free(path);
        try set.add(path);
    }
    try @import("resident_pages.zig").applyImages(set);
    try dl.bind(set);
    _ = @import("looper").ALooper_prepare(1) orelse return error.LooperFailed;
    const executable_directory = try std.fs.selfExeDirPathAlloc(allocator);
    defer allocator.free(executable_directory);
    const bridge_path = try std.fs.path.join(allocator, &.{ executable_directory, "jni-library.so" });
    defer allocator.free(bridge_path);
    var bridge = try std.DynLib.open(bridge_path);
    const prepare = bridge.lookup(*const fn () callconv(.c) *anyopaque, "dave_jni_vm") orelse return error.MissingVm;
    const init = bridge.lookup(*const fn (?*anyopaque) callconv(.c) void, "dave_jni_init") orelse return error.MissingInit;
    const set_apks = bridge.lookup(*const fn ([*:0]const u8) callconv(.c) void, "dave_jni_set_apk_directory") orelse return error.MissingApkConfiguration;
    const original_base = try std.fs.path.join(allocator, &.{ data_directory, "base.apk" });
    defer allocator.free(original_base);
    const apk_directory = if (std.fs.cwd().access(original_base, .{}))
        try allocator.dupeZ(u8, data_directory)
    else |_|
        try std.fs.path.joinZ(allocator, &.{ data_directory, "..", "apk" });
    defer allocator.free(apk_directory);
    set_apks(apk_directory);
    const vm_handle = prepare();
    managed_memory_operation = bridge.lookup(@typeInfo(@TypeOf(managed_memory_operation)).optional.child, "dave_managed_memory_operation") orelse return error.MissingManagedMemoryBridge;
    @import("guest_pages").prepare = bridge.lookup(*const fn (?*const anyopaque, usize) callconv(.c) void, "dave_guest_io_buffer") orelse return error.MissingManagedMemoryBridge;
    const ready = bridge.lookup(*const fn () callconv(.c) void, "dave_managed_memory_bridge_ready") orelse return error.MissingManagedMemoryBridge;
    ready();
    const start = bridge.lookup(*const fn () callconv(.c) void, "dave_graphics_init") orelse return error.MissingGraphics;
    start();
    const sensor_count = bridge.lookup(*const fn () callconv(.c) c_int, "dave_sensor_count") orelse return error.MissingSensorInventory;
    @import("sensors.zig").configure(sensor_count);
    graphics_lookup = bridge.lookup(*const fn ([*:0]const u8) callconv(.c) ?*anyopaque, "dave_graphics_lookup") orelse return error.MissingGraphics;
    const entry = try set.open("libmain.so");
    const onload: *const fn (*anyopaque, ?*anyopaque) callconv(.c) i32 = @ptrFromInt(try set.symbol(entry, "JNI_OnLoad") orelse return error.MissingOnload);
    if (onload(vm_handle, null) != 0x00010006) return error.JniVersion;
    const load_libraries = bridge.lookup(*const fn ([*:0]const u8) callconv(.c) bool, "dave_jni_load_libraries") orelse return error.MissingNativeLoader;
    const directory_z = try allocator.dupeZ(u8, library_directory);
    defer allocator.free(directory_z);
    if (!load_libraries(directory_z)) return error.NativeLoaderFailed;
    try configureShaders(set, &bridge);
    init(null);
    const render = bridge.lookup(*const fn (ManagedLookup, *const fn (u32) callconv(.c) void) callconv(.c) void, "dave_jni_render") orelse return error.MissingRender;
    render_libraries = set;
    render_il2cpp = try set.openLoaded("libil2cpp.so");
    managed_symbols.reset();
    render(managedSymbol, managedReady);
    const finish = bridge.lookup(*const fn () callconv(.c) void, "dave_graphics_shutdown") orelse return error.MissingGraphics;
    finish();
}

fn initializeThread() callconv(.c) void {
    if (guest_tls_initialize() != 1) std.os.linux.exit_group(90);
}

fn configureShaders(set: *dl.libraries.Set, bridge: *std.DynLib) !void {
    const unity_entry = try set.openLoaded("libunity.so");
    const onload_address = try set.symbol(unity_entry, "JNI_OnLoad") orelse return error.MissingOnload;
    const base = onload_address - 0x9714d0;
    const configure = bridge.lookup(*const fn (usize) callconv(.c) void, "dave_unity_memory_base") orelse return error.MissingUnityMemoryBackend;
    configure(base);
    const setter_code: [*]const u8 = @ptrFromInt(base + 0x11977e0);
    const getter_code: [*]const u8 = @ptrFromInt(base + 0x11977ec);
    if (!std.mem.eql(u8, setter_code[0..12], &.{ 0xa8, 0x33, 0x00, 0xb0, 0x00, 0xd9, 0x06, 0xb9, 0xc0, 0x03, 0x5f, 0xd6 }) or
        !std.mem.eql(u8, getter_code[0..12], &.{ 0xa8, 0x33, 0x00, 0xb0, 0x00, 0xd9, 0x46, 0xb9, 0xc0, 0x03, 0x5f, 0xd6 })) return error.UnsupportedShaderChunkMethods;
    const set_chunks: *const fn (c_int) callconv(.c) void = @ptrFromInt(base + 0x11977e0);
    const get_chunks: *const fn () callconv(.c) c_int = @ptrFromInt(base + 0x11977ec);
    set_chunks(1);
    if (get_chunks() != 1) return error.ShaderChunkLimitFailed;
}
