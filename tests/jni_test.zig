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
