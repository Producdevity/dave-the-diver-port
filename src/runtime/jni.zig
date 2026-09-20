const std = @import("std");

pub const version: i32 = 0x00010006;
pub const NativeMethod = extern struct {
    name: [*:0]const u8,
    signature: [*:0]const u8,
    function: ?*const anyopaque,
};
pub const Declaration = struct { name: []const u8, signature: []const u8 };
const Method = struct { name: []u8, signature: []u8, function: ?*const anyopaque = null };
const Class = struct { name: []u8, methods: []Method };
pub const Reference = struct { class: *Class };
pub const Pending = enum { out_of_memory, class_not_found, no_such_method };
const Entry = ?*const anyopaque;
pub const VmHandle = *const [8]Entry;
pub const EnvironmentHandle = *const [233]Entry;
threadlocal var current: ?*Environment = null;

pub const Vm = struct {
    functions: VmHandle = &invocation_table,
    allocator: std.mem.Allocator,
    mutex: std.Thread.Mutex = .{},
    classes: std.StringHashMapUnmanaged(*Class) = .{},
    globals: std.ArrayListUnmanaged(*Reference) = .{},
    attached: usize = 0,

    pub fn init(allocator: std.mem.Allocator) Vm {
        return .{ .allocator = allocator };
    }

    // Stop and join native workers before releasing the VM or its guest libraries.
    pub fn deinit(self: *Vm) !void {
        if (self.attached != 0) return error.ThreadsStillAttached;
        for (self.globals.items) |reference| self.allocator.destroy(reference);
        self.globals.deinit(self.allocator);
        var classes = self.classes.valueIterator();
        while (classes.next()) |class| self.freeClass(class.*);
        self.classes.deinit(self.allocator);
        self.* = undefined;
    }

    fn freeClass(self: *Vm, class: *Class) void {
        for (class.methods) |method| {
            self.allocator.free(method.name);
            self.allocator.free(method.signature);
        }
        self.allocator.free(class.methods);
        self.allocator.free(class.name);
        self.allocator.destroy(class);
    }

    pub fn defineClass(self: *Vm, name: []const u8, declarations: []const Declaration) !void {
        self.mutex.lock();
        defer self.mutex.unlock();
        if (self.classes.contains(name)) return error.ClassAlreadyDefined;
        const class = try self.allocator.create(Class);
        errdefer self.allocator.destroy(class);
        const owned_name = try self.allocator.dupe(u8, name);
        errdefer self.allocator.free(owned_name);
        const methods = try self.allocator.alloc(Method, declarations.len);
        errdefer self.allocator.free(methods);
        var initialized: usize = 0;
        errdefer for (methods[0..initialized]) |method| {
            self.allocator.free(method.name);
            self.allocator.free(method.signature);
        };
        for (declarations, methods) |declaration, *method| {
            method.name = try self.allocator.dupe(u8, declaration.name);
            method.signature = self.allocator.dupe(u8, declaration.signature) catch |err| {
                self.allocator.free(method.name);
                return err;
            };
            method.function = null;
            initialized += 1;
        }
        class.* = .{ .name = owned_name, .methods = methods };
        try self.classes.put(self.allocator, owned_name, class);
    }

    pub fn native(self: *Vm, class_name: []const u8, name: []const u8, signature: []const u8) ?*const anyopaque {
        self.mutex.lock();
        defer self.mutex.unlock();
        const class = self.classes.get(class_name) orelse return null;
        const method = findMethod(class, name, signature) orelse return null;
        return method.function;
    }

    pub fn attach(self: *Vm) !*Environment {
        if (current) |environment| {
            if (environment.vm != self) return error.AnotherVmAttached;
            return environment;
        }
        const environment = try self.allocator.create(Environment);
        environment.* = .{ .vm = self };
        self.mutex.lock();
        self.attached += 1;
        self.mutex.unlock();
        current = environment;
        return environment;
    }

    pub fn detach(self: *Vm) void {
        const environment = current orelse return;
        if (environment.vm != self) return;
        environment.clearLocals(0);
        environment.locals.deinit(self.allocator);
        environment.frames.deinit(self.allocator);
        current = null;
        self.allocator.destroy(environment);
        self.mutex.lock();
        self.attached -= 1;
        self.mutex.unlock();
    }
};

pub const Environment = struct {
    functions: EnvironmentHandle = &native_table,
    vm: *Vm,
    pending: ?Pending = null,
    locals: std.ArrayListUnmanaged(?*Reference) = .{},
    frames: std.ArrayListUnmanaged(usize) = .{},

    fn local(self: *Environment, class: *Class) ?*Reference {
        const allocator = self.vm.allocator;
        const reference = allocator.create(Reference) catch {
            self.pending = .out_of_memory;
            return null;
        };
        reference.* = .{ .class = class };
        self.locals.append(allocator, reference) catch {
            allocator.destroy(reference);
            self.pending = .out_of_memory;
            return null;
        };
        return reference;
    }

    fn clearLocals(self: *Environment, start: usize) void {
        for (self.locals.items[start..]) |reference| {
            if (reference) |value| self.vm.allocator.destroy(value);
        }
        self.locals.shrinkRetainingCapacity(start);
    }

    fn resolve(self: *Environment, reference: ?*Reference) ?*Class {
        const value = reference orelse return null;
        for (self.locals.items) |local_reference| {
            if (local_reference == value) return value.class;
        }
        for (self.vm.globals.items) |global_reference| {
            if (global_reference == value) return value.class;
        }
        return null;
    }
};

fn supported(requested: i32) bool {
    return requested == 0x10001 or requested == 0x10002 or requested == 0x10004 or requested == version;
}

fn getEnv(handle: *VmHandle, output: *?*EnvironmentHandle, requested: i32) callconv(.c) i32 {
    const vm: *Vm = @fieldParentPtr("functions", handle);
    output.* = null;
    if (!supported(requested)) return -3;
    const environment = current orelse return -2;
    if (environment.vm != vm) return -2;
    output.* = &environment.functions;
    return 0;
}

const AttachArgs = extern struct { version: i32, name: ?[*:0]const u8, group: ?*Reference };
fn attachThread(handle: *VmHandle, output: *?*EnvironmentHandle, args: ?*const AttachArgs) callconv(.c) i32 {
    const vm: *Vm = @fieldParentPtr("functions", handle);
    output.* = null;
    if (args) |arguments| {
        if (!supported(arguments.version)) return -3;
    }
    const environment = vm.attach() catch return -1;
    output.* = &environment.functions;
    return 0;
}

fn detachThread(handle: *VmHandle) callconv(.c) i32 {
    const vm: *Vm = @fieldParentPtr("functions", handle);
    vm.detach();
    return 0;
}

fn getVersion(_: *EnvironmentHandle) callconv(.c) i32 {
    return version;
}

fn getVm(handle: *EnvironmentHandle, output: **VmHandle) callconv(.c) i32 {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    output.* = &environment.vm.functions;
    return 0;
}

fn findClass(handle: *EnvironmentHandle, name: [*:0]const u8) callconv(.c) ?*Reference {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    environment.vm.mutex.lock();
    defer environment.vm.mutex.unlock();
    const class = environment.vm.classes.get(std.mem.span(name)) orelse {
        environment.pending = .class_not_found;
        return null;
    };
    return environment.local(class);
}

fn newLocal(handle: *EnvironmentHandle, reference: ?*Reference) callconv(.c) ?*Reference {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    environment.vm.mutex.lock();
    defer environment.vm.mutex.unlock();
    return environment.local(environment.resolve(reference) orelse return null);
}

fn deleteLocal(handle: *EnvironmentHandle, reference: ?*Reference) callconv(.c) void {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    if (reference == null) return;
    for (environment.locals.items) |*entry| {
        if (entry.* == reference) {
            environment.vm.allocator.destroy(reference.?);
            entry.* = null;
            return;
        }
    }
}

fn newGlobal(handle: *EnvironmentHandle, reference: ?*Reference) callconv(.c) ?*Reference {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    const vm = environment.vm;
    vm.mutex.lock();
    defer vm.mutex.unlock();
    const class = environment.resolve(reference) orelse return null;
    const result = vm.allocator.create(Reference) catch {
        environment.pending = .out_of_memory;
        return null;
    };
    result.* = .{ .class = class };
    vm.globals.append(vm.allocator, result) catch {
        vm.allocator.destroy(result);
        environment.pending = .out_of_memory;
        return null;
    };
    return result;
}

fn deleteGlobal(handle: *EnvironmentHandle, reference: ?*Reference) callconv(.c) void {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    const vm = environment.vm;
    vm.mutex.lock();
    defer vm.mutex.unlock();
    for (vm.globals.items, 0..) |entry, index| {
        if (entry == reference) {
            vm.allocator.destroy(vm.globals.swapRemove(index));
            return;
        }
    }
}

fn sameObject(handle: *EnvironmentHandle, a: ?*Reference, b: ?*Reference) callconv(.c) u8 {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    if (a == null or b == null) return @intFromBool(a == b);
    environment.vm.mutex.lock();
    defer environment.vm.mutex.unlock();
    const class = environment.resolve(a) orelse return 0;
    return @intFromBool(class == environment.resolve(b));
}

fn ensureCapacity(handle: *EnvironmentHandle, capacity: i32) callconv(.c) i32 {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    if (capacity < 0) return -1;
    environment.locals.ensureUnusedCapacity(environment.vm.allocator, @intCast(capacity)) catch {
        environment.pending = .out_of_memory;
        return -1;
    };
    return 0;
}

fn pushFrame(handle: *EnvironmentHandle, capacity: i32) callconv(.c) i32 {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    if (ensureCapacity(handle, capacity) != 0) return -1;
    environment.frames.append(environment.vm.allocator, environment.locals.items.len) catch {
        environment.pending = .out_of_memory;
        return -1;
    };
    return 0;
}

fn popFrame(handle: *EnvironmentHandle, result: ?*Reference) callconv(.c) ?*Reference {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    const start = environment.frames.pop() orelse return null;
    environment.vm.mutex.lock();
    defer environment.vm.mutex.unlock();
    const class = environment.resolve(result);
    environment.clearLocals(start);
    return environment.local(class orelse return null);
}

fn findMethod(class: *Class, name: []const u8, signature: []const u8) ?*Method {
    for (class.methods) |*method| {
        if (std.mem.eql(u8, name, method.name) and std.mem.eql(u8, signature, method.signature)) return method;
    }
    return null;
}

fn registerNatives(handle: *EnvironmentHandle, reference: *Reference, methods: [*]const NativeMethod, count: i32) callconv(.c) i32 {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    const vm = environment.vm;
    vm.mutex.lock();
    defer vm.mutex.unlock();
    const class = environment.resolve(reference) orelse return -1;
    if (count < 0) return -1;
    for (methods[0..@intCast(count)]) |method| {
        if (method.function == null or findMethod(class, std.mem.span(method.name), std.mem.span(method.signature)) == null) {
            environment.pending = .no_such_method;
            return -1;
        }
    }
    for (methods[0..@intCast(count)]) |method|
        findMethod(class, std.mem.span(method.name), std.mem.span(method.signature)).?.function = method.function;
    return 0;
}

fn unregisterNatives(handle: *EnvironmentHandle, reference: *Reference) callconv(.c) i32 {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    environment.vm.mutex.lock();
    defer environment.vm.mutex.unlock();
    const class = environment.resolve(reference) orelse return -1;
    for (class.methods) |*method| method.function = null;
    return 0;
}

fn exceptionCheck(handle: *EnvironmentHandle) callconv(.c) u8 {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    return @intFromBool(environment.pending != null);
}

fn exceptionClear(handle: *EnvironmentHandle) callconv(.c) void {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    environment.pending = null;
}

fn fatalError(_: *EnvironmentHandle, message: [*:0]const u8) callconv(.c) noreturn {
    std.debug.print("JNI fatal error: {s}\n", .{message});
    std.process.abort();
}

const invocation_table: [8]Entry = .{ null, null, null, null, @ptrCast(&attachThread), @ptrCast(&detachThread), @ptrCast(&getEnv), @ptrCast(&attachThread) };

// Class references and native registration only; unsupported JNI entries remain null.
const native_table: [233]Entry = table: {
    var entries: [233]Entry = @splat(null);
    entries[4] = @ptrCast(&getVersion);
    entries[6] = @ptrCast(&findClass);
    entries[17] = @ptrCast(&exceptionClear);
    entries[18] = @ptrCast(&fatalError);
    entries[19] = @ptrCast(&pushFrame);
    entries[20] = @ptrCast(&popFrame);
    entries[21] = @ptrCast(&newGlobal);
    entries[22] = @ptrCast(&deleteGlobal);
    entries[23] = @ptrCast(&deleteLocal);
    entries[24] = @ptrCast(&sameObject);
    entries[25] = @ptrCast(&newLocal);
    entries[26] = @ptrCast(&ensureCapacity);
    entries[215] = @ptrCast(&registerNatives);
    entries[216] = @ptrCast(&unregisterNatives);
    entries[219] = @ptrCast(&getVm);
    entries[228] = @ptrCast(&exceptionCheck);
    break :table entries;
};
