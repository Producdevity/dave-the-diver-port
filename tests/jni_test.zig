const std = @import("std");
const jni = @import("jni");
const expect = std.testing.expect;
const equal = std.testing.expectEqual;

fn entry(comptime T: type, environment: *jni.Environment, index: usize) T {
    return @ptrCast(@alignCast(environment.functions[index].?));
}

const FindClass = *const fn (*jni.EnvironmentHandle, [*:0]const u8) callconv(.c) ?*jni.Reference;
const ReferenceCall = *const fn (*jni.EnvironmentHandle, ?*jni.Reference) callconv(.c) ?*jni.Reference;
const DeleteReference = *const fn (*jni.EnvironmentHandle, ?*jni.Reference) callconv(.c) void;
const Register = *const fn (*jni.EnvironmentHandle, *jni.Reference, [*]const jni.NativeMethod, i32) callconv(.c) i32;
const NewString = *const fn (*jni.EnvironmentHandle, ?[*]const u16, i32) callconv(.c) ?*jni.Reference;
const NewStringUtf = *const fn (*jni.EnvironmentHandle, [*:0]const u8) callconv(.c) ?*jni.Reference;
const Length = *const fn (*jni.EnvironmentHandle, *jni.Reference) callconv(.c) i32;
const UtfChars = *const fn (*jni.EnvironmentHandle, *jni.Reference, ?*u8) callconv(.c) ?[*:0]const u8;
const ReleaseUtf = *const fn (*jni.EnvironmentHandle, *jni.Reference, [*:0]const u8) callconv(.c) void;

fn first() callconv(.c) i32 {
    return 12;
}

fn second() callconv(.c) i32 {
    return 34;
}

fn allocationLifecycle(allocator: std.mem.Allocator) !void {
    var vm = jni.Vm.init(allocator);
    defer vm.deinit() catch unreachable;
    try vm.defineClass("test/Allocation", &.{.{ .name = "run", .signature = "()I" }});
    const environment = try vm.attach();
    defer vm.detach();
    const class = entry(FindClass, environment, 6)(&environment.functions, "test/Allocation") orelse return error.OutOfMemory;
    _ = entry(ReferenceCall, environment, 21)(&environment.functions, class) orelse return error.OutOfMemory;
    const object = entry(ReferenceCall, environment, 27)(&environment.functions, class) orelse return error.OutOfMemory;
    _ = entry(ReferenceCall, environment, 21)(&environment.functions, object) orelse return error.OutOfMemory;
}

test "objects retain identity and class ancestry across local and global references" {
    var vm = jni.Vm.init(std.testing.allocator);
    defer vm.deinit() catch unreachable;
    try vm.defineClass("java/lang/Object", &.{});
    try vm.defineSubclass("java/lang/Class", "java/lang/Object", &.{});
    try vm.defineSubclass("java/lang/String", "java/lang/Object", &.{});
    try vm.defineSubclass("android/content/Context", "java/lang/Object", &.{});
    try vm.defineSubclass("android/app/Activity", "android/content/Context", &.{});
    try std.testing.expectError(error.UnknownSuperclass, vm.defineSubclass("invalid", "missing", &.{}));
    const env = try vm.attach();
    defer vm.detach();
    const find = entry(FindClass, env, 6);
    const activity = find(&env.functions, "android/app/Activity").?;
    const context = find(&env.functions, "android/content/Context").?;
    const string_class = find(&env.functions, "java/lang/String").?;
    const class_class = find(&env.functions, "java/lang/Class").?;
    const allocate = entry(ReferenceCall, env, 27);
    const object = allocate(&env.functions, activity).?;
    const other = allocate(&env.functions, activity).?;
    const global = entry(ReferenceCall, env, 21)(&env.functions, object).?;
    const same = entry(*const fn (*jni.EnvironmentHandle, ?*jni.Reference, ?*jni.Reference) callconv(.c) u8, env, 24);
    const instance = entry(*const fn (*jni.EnvironmentHandle, ?*jni.Reference, *jni.Reference) callconv(.c) u8, env, 32);
    try equal(1, same(&env.functions, object, global));
    try equal(0, same(&env.functions, other, global));
    try equal(1, instance(&env.functions, object, activity));
    try equal(1, instance(&env.functions, object, context));
    try equal(0, instance(&env.functions, object, string_class));
    try equal(1, instance(&env.functions, null, context));
    entry(DeleteReference, env, 23)(&env.functions, object);
    const get_class = entry(ReferenceCall, env, 31);
    try equal(1, same(&env.functions, activity, get_class(&env.functions, global)));
    try equal(1, same(&env.functions, class_class, get_class(&env.functions, activity)));
    const text = entry(NewStringUtf, env, 167)(&env.functions, "owned").?;
    try equal(1, same(&env.functions, string_class, get_class(&env.functions, text)));
    try equal(1, instance(&env.functions, text, string_class));
    try expect(allocate(&env.functions, text) == null);
    try equal(jni.Pending.invalid_argument, env.pending.?);
    entry(DeleteReference, env, 22)(&env.functions, global);
}

test "allocation failures release partial classes, environments and references" {
    try std.testing.checkAllAllocationFailures(std.testing.allocator, allocationLifecycle, .{});
}

test "JNI invocation ABI attaches each thread and rejects unsupported versions" {
    var vm = jni.Vm.init(std.testing.allocator);
    defer vm.deinit() catch unreachable;
    const get_env: *const fn (*jni.VmHandle, *?*jni.EnvironmentHandle, i32) callconv(.c) i32 = @ptrCast(@alignCast(vm.functions[6].?));
    const attach: *const fn (*jni.VmHandle, *?*jni.EnvironmentHandle, ?*anyopaque) callconv(.c) i32 = @ptrCast(@alignCast(vm.functions[4].?));
    const detach: *const fn (*jni.VmHandle) callconv(.c) i32 = @ptrCast(@alignCast(vm.functions[5].?));
    var handle: ?*jni.EnvironmentHandle = null;
    try equal(@as(i32, -2), get_env(&vm.functions, &handle, jni.version));
    try expect(handle == null);
    try equal(@as(i32, 0), attach(&vm.functions, &handle, null));
    defer _ = detach(&vm.functions);
    const attached = handle;
    try equal(@as(i32, 0), attach(&vm.functions, &handle, null));
    try expect(attached == handle);
    try equal(@as(usize, 1), vm.attached);
    try equal(@as(i32, -3), get_env(&vm.functions, &handle, 0x10009));
    try expect(handle == null);
    try equal(@as(i32, 0), get_env(&vm.functions, &handle, jni.version));
    try expect(handle == attached);
    try std.testing.expectError(error.ThreadsStillAttached, vm.deinit());
    const Worker = struct {
        vm: *jni.Vm,
        main: *jni.EnvironmentHandle,
        valid: bool = false,
        fn run(self: *@This()) void {
            const environment = self.vm.attach() catch return;
            defer self.vm.detach();
            self.valid = &environment.functions != self.main;
        }
    };
    var worker = Worker{ .vm = &vm, .main = attached.? };
    const thread = try std.Thread.spawn(.{}, Worker.run, .{&worker});
    thread.join();
    try expect(worker.valid);
    try equal(@as(usize, 1), vm.attached);
}

test "native registration preserves overloads and rejects undeclared methods atomically" {
    var vm = jni.Vm.init(std.testing.allocator);
    defer vm.deinit() catch unreachable;
    try vm.defineClass("test/Native", &.{ .{ .name = "run", .signature = "()I" }, .{ .name = "run", .signature = "(I)I" } });
    const environment = try vm.attach();
    defer vm.detach();
    const class = entry(FindClass, environment, 6)(&environment.functions, "test/Native").?;
    const register = entry(Register, environment, 215);
    var methods = [_]jni.NativeMethod{
        .{ .name = "run", .signature = "()I", .function = @ptrCast(&first) },
        .{ .name = "run", .signature = "(I)I", .function = @ptrCast(&second) },
    };
    try equal(@as(i32, 0), register(&environment.functions, class, &methods, 2));
    try expect(vm.native("test/Native", "run", "()I") == @as(*const anyopaque, @ptrCast(&first)));
    try expect(vm.native("test/Native", "run", "(I)I") == @as(*const anyopaque, @ptrCast(&second)));
    methods[0].function = @ptrCast(&second);
    methods[1].signature = "()V";
    try equal(@as(i32, -1), register(&environment.functions, class, &methods, 2));
    try equal(jni.Pending.no_such_method, environment.pending.?);
    try expect(vm.native("test/Native", "run", "()I") == @as(*const anyopaque, @ptrCast(&first)));
    const unregister = entry(*const fn (*jni.EnvironmentHandle, *jni.Reference) callconv(.c) i32, environment, 216);
    try equal(@as(i32, 0), unregister(&environment.functions, class));
    try expect(vm.native("test/Native", "run", "()I") == null);
}

test "local frames preserve their result and global classes survive thread detachment" {
    var vm = jni.Vm.init(std.testing.allocator);
    defer vm.deinit() catch unreachable;
    try vm.defineClass("test/Class", &.{});
    const environment = try vm.attach();
    const find = entry(FindClass, environment, 6);
    const new_global = entry(ReferenceCall, environment, 21);
    const push = entry(*const fn (*jni.EnvironmentHandle, i32) callconv(.c) i32, environment, 19);
    const pop = entry(ReferenceCall, environment, 20);
    const outer = find(&environment.functions, "test/Class").?;
    try equal(@as(i32, 0), push(&environment.functions, 8));
    const inner = find(&environment.functions, "test/Class").?;
    const deleted = find(&environment.functions, "test/Class").?;
    entry(DeleteReference, environment, 23)(&environment.functions, deleted);
    const preserved = pop(&environment.functions, inner).?;
    const same = entry(*const fn (*jni.EnvironmentHandle, ?*jni.Reference, ?*jni.Reference) callconv(.c) u8, environment, 24);
    try equal(@as(u8, 1), same(&environment.functions, outer, preserved));
    try equal(@as(usize, 2), environment.locals.items.len);
    const global = new_global(&environment.functions, preserved).?;
    vm.detach();
    const next = try vm.attach();
    defer vm.detach();
    const local = entry(ReferenceCall, next, 25)(&next.functions, global);
    try expect(local != null);
    entry(DeleteReference, next, 22)(&next.functions, global);
    try equal(@as(usize, 0), vm.globals.items.len);
    try expect(find(&next.functions, "test/Missing") == null);
    try equal(jni.Pending.class_not_found, next.pending.?);
    entry(*const fn (*jni.EnvironmentHandle) callconv(.c) void, next, 17)(&next.functions);
    try expect(next.pending == null);
}

const string_units = [_]u16{ 'A', 0, 0x7ff, 0x800, 0xd83d, 0xde00, 0xdc01 };
const string_utf = "A\xc0\x80\xdf\xbf\xe0\xa0\x80\xed\xa0\xbd\xed\xb8\x80\xed\xb0\x81";

test "JNI strings preserve NUL, supplementary characters and lone surrogates" {
    var vm = jni.Vm.init(std.testing.allocator);
    defer vm.deinit() catch unreachable;
    const environment = try vm.attach();
    defer vm.detach();
    const from_units = entry(NewString, environment, 163)(&environment.functions, &string_units, string_units.len).?;
    const from_utf = entry(NewStringUtf, environment, 167)(&environment.functions, string_utf).?;
    for ([_]*jni.Reference{ from_units, from_utf }) |string| {
        try equal(@as(i32, string_units.len), entry(Length, environment, 164)(&environment.functions, string));
        try equal(@as(i32, string_utf.len), entry(Length, environment, 168)(&environment.functions, string));
        var copied: u8 = 9;
        const bytes = entry(UtfChars, environment, 169)(&environment.functions, string, &copied).?;
        try equal(@as(u8, 0), copied);
        try std.testing.expectEqualStrings(string_utf, std.mem.span(bytes));
        const get = entry(*const fn (*jni.EnvironmentHandle, *jni.Reference, ?*u8) callconv(.c) ?[*]const u16, environment, 165);
        const units = get(&environment.functions, string, null).?;
        try std.testing.expectEqualSlices(u16, &string_units, units[0..string_units.len]);
        entry(ReleaseUtf, environment, 170)(&environment.functions, string, bytes);
        entry(*const fn (*jni.EnvironmentHandle, *jni.Reference, [*]const u16) callconv(.c) void, environment, 166)(&environment.functions, string, units);
    }
    try equal(@as(usize, 0), environment.leases.items.len);
    const empty = entry(NewString, environment, 163)(&environment.functions, null, 0).?;
    try equal(@as(i32, 0), entry(Length, environment, 164)(&environment.functions, empty));
    try equal(@as(i32, 0), entry(Length, environment, 168)(&environment.functions, empty));
}

test "string regions check UTF-16 bounds before writing and do not add a terminator" {
    var vm = jni.Vm.init(std.testing.allocator);
    defer vm.deinit() catch unreachable;
    const environment = try vm.attach();
    defer vm.detach();
    const string = entry(NewStringUtf, environment, 167)(&environment.functions, string_utf).?;
    const region = entry(*const fn (*jni.EnvironmentHandle, *jni.Reference, i32, i32, [*]u16) callconv(.c) void, environment, 220);
    const utf_region = entry(*const fn (*jni.EnvironmentHandle, *jni.Reference, i32, i32, [*]u8) callconv(.c) void, environment, 221);
    var units: [4]u16 = @splat(0xbeef);
    region(&environment.functions, string, 4, 2, &units);
    try std.testing.expectEqualSlices(u16, &.{ 0xd83d, 0xde00, 0xbeef, 0xbeef }, &units);
    var bytes: [8]u8 = @splat(0xa5);
    utf_region(&environment.functions, string, 4, 2, &bytes);
    try std.testing.expectEqualSlices(u8, "\xed\xa0\xbd\xed\xb8\x80\xa5\xa5", &bytes);
    const before = bytes;
    utf_region(&environment.functions, string, -1, 2, &bytes);
    try equal(jni.Pending.string_bounds, environment.pending.?);
    try std.testing.expectEqualSlices(u8, &before, &bytes);
    utf_region(&environment.functions, string, 6, std.math.maxInt(i32), &bytes);
    try std.testing.expectEqualSlices(u8, &before, &bytes);
    utf_region(&environment.functions, string, string_units.len, 0, &bytes);
    try std.testing.expectEqualSlices(u8, &before, &bytes);
}

test "string buffers survive local frames and references have object identity" {
    var vm = jni.Vm.init(std.testing.allocator);
    defer vm.deinit() catch unreachable;
    const environment = try vm.attach();
    const push = entry(*const fn (*jni.EnvironmentHandle, i32) callconv(.c) i32, environment, 19);
    try equal(@as(i32, 0), push(&environment.functions, 2));
    const inner = entry(NewStringUtf, environment, 167)(&environment.functions, "shared").?;
    const chars = entry(UtfChars, environment, 169)(&environment.functions, inner, null).?;
    const result = entry(ReferenceCall, environment, 20)(&environment.functions, inner).?;
    try std.testing.expectEqualStrings("shared", std.mem.span(chars));
    const global = entry(ReferenceCall, environment, 21)(&environment.functions, result).?;
    const equal_value = entry(NewStringUtf, environment, 167)(&environment.functions, "shared").?;
    const same = entry(*const fn (*jni.EnvironmentHandle, ?*jni.Reference, ?*jni.Reference) callconv(.c) u8, environment, 24);
    try equal(@as(u8, 1), same(&environment.functions, result, global));
    try equal(@as(u8, 0), same(&environment.functions, result, equal_value));
    entry(ReleaseUtf, environment, 170)(&environment.functions, global, chars);
    vm.detach();
    const next = try vm.attach();
    defer vm.detach();
    const next_chars = entry(UtfChars, next, 169)(&next.functions, global, null).?;
    try std.testing.expectEqualStrings("shared", std.mem.span(next_chars));
    entry(DeleteReference, next, 22)(&next.functions, global);
    // Detach must also release an outstanding native buffer lease.
}

fn stringAllocationLifecycle(allocator: std.mem.Allocator) !void {
    var vm = jni.Vm.init(allocator);
    defer vm.deinit() catch unreachable;
    const environment = try vm.attach();
    defer vm.detach();
    const string = entry(NewStringUtf, environment, 167)(&environment.functions, string_utf) orelse return error.OutOfMemory;
    _ = entry(UtfChars, environment, 169)(&environment.functions, string, null) orelse return error.OutOfMemory;
    _ = entry(ReferenceCall, environment, 21)(&environment.functions, string) orelse return error.OutOfMemory;
}

test "string allocation failures and malformed encodings leave no owned allocations" {
    try std.testing.checkAllAllocationFailures(std.testing.allocator, stringAllocationLifecycle, .{});
    var vm = jni.Vm.init(std.testing.allocator);
    defer vm.deinit() catch unreachable;
    const environment = try vm.attach();
    defer vm.detach();
    for ([_][*:0]const u8{ "\xc1\x81", "\xe0\x80\x80", "\xf0\x9f\x98\x80", "\xed\xa0", "\x80" }) |invalid| {
        try expect(entry(NewStringUtf, environment, 167)(&environment.functions, invalid) == null);
        try equal(jni.Pending.invalid_argument, environment.pending.?);
    }
}
