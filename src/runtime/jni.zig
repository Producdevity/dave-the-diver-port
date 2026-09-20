const std = @import("std");
const strings = @import("jni_string.zig");
const String = strings.String;

pub const version: i32 = 0x00010006;
pub const NativeMethod = extern struct {
    name: [*:0]const u8,
    signature: [*:0]const u8,
    function: ?*const anyopaque,
};
pub const Declaration = struct { name: []const u8, signature: []const u8 };
const Method = struct { name: []u8, signature: []u8, function: ?*const anyopaque = null };
const Class = struct { name: []u8, methods: []Method, parent: ?*Class = null };
const Instance = struct {
    class: *Class,
    references: std.atomic.Value(usize) = .init(1),
};
const Object = union(enum) {
    class: *Class,
    string: *String,
    instance: *Instance,

    fn retain(self: Object) void {
        if (self == .string) self.string.retain();
        if (self == .instance) _ = self.instance.references.fetchAdd(1, .monotonic);
    }
    fn release(self: Object, allocator: std.mem.Allocator) void {
        if (self == .string) self.string.release(allocator);
        if (self == .instance and self.instance.references.fetchSub(1, .acq_rel) == 1) allocator.destroy(self.instance);
    }
};
pub const Reference = struct {
    object: Object,
    fn destroy(self: *Reference, allocator: std.mem.Allocator) void {
        self.object.release(allocator);
        allocator.destroy(self);
    }
};
const Lease = struct { string: *String, utf: bool };
pub const Pending = enum { out_of_memory, class_not_found, no_such_method, invalid_argument, string_bounds };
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
        for (self.globals.items) |reference| reference.destroy(self.allocator);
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
        return self.defineSubclass(name, null, declarations);
    }

    pub fn defineSubclass(self: *Vm, name: []const u8, parent_name: ?[]const u8, declarations: []const Declaration) !void {
        self.mutex.lock();
        defer self.mutex.unlock();
        if (self.classes.contains(name)) return error.ClassAlreadyDefined;
        const parent = if (parent_name) |base| self.classes.get(base) orelse return error.UnknownSuperclass else null;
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
        class.* = .{ .name = owned_name, .methods = methods, .parent = parent };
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
        for (environment.leases.items) |lease| lease.string.release(self.allocator);
        environment.leases.deinit(self.allocator);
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
    leases: std.ArrayListUnmanaged(Lease) = .{},

    fn local(self: *Environment, object: Object) ?*Reference {
        const allocator = self.vm.allocator;
        const reference = allocator.create(Reference) catch {
            self.pending = .out_of_memory;
            return null;
        };
        reference.* = .{ .object = object };
        self.locals.append(allocator, reference) catch {
            allocator.destroy(reference);
            self.pending = .out_of_memory;
            return null;
        };
        object.retain();
        return reference;
    }

    fn clearLocals(self: *Environment, start: usize) void {
        for (self.locals.items[start..]) |reference| {
            if (reference) |value| value.destroy(self.vm.allocator);
        }
        self.locals.shrinkRetainingCapacity(start);
    }

    fn resolve(self: *Environment, reference: ?*Reference) ?Object {
        const value = reference orelse return null;
        for (self.locals.items) |local_reference| {
            if (local_reference == value) return value.object;
        }
        for (self.vm.globals.items) |global_reference| {
            if (global_reference == value) return value.object;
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
    return environment.local(.{ .class = class });
}

fn allocateObject(handle: *EnvironmentHandle, reference: *Reference) callconv(.c) ?*Reference {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    const vm = environment.vm;
    vm.mutex.lock();
    defer vm.mutex.unlock();
    const object = environment.resolve(reference) orelse return null;
    if (object != .class) {
        environment.pending = .invalid_argument;
        return null;
    }
    const instance = vm.allocator.create(Instance) catch {
        environment.pending = .out_of_memory;
        return null;
    };
    instance.* = .{ .class = object.class };
    const value = Object{ .instance = instance };
    defer value.release(vm.allocator);
    return environment.local(value);
}

fn objectClass(environment: *Environment, object: Object) ?*Class {
    return switch (object) {
        .instance => |instance| instance.class,
        .class => environment.vm.classes.get("java/lang/Class"),
        .string => environment.vm.classes.get("java/lang/String"),
    };
}

fn getObjectClass(handle: *EnvironmentHandle, reference: *Reference) callconv(.c) ?*Reference {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    environment.vm.mutex.lock();
    defer environment.vm.mutex.unlock();
    const class = objectClass(environment, environment.resolve(reference) orelse return null) orelse {
        environment.pending = .class_not_found;
        return null;
    };
    return environment.local(.{ .class = class });
}

fn isInstanceOf(handle: *EnvironmentHandle, reference: ?*Reference, class_reference: *Reference) callconv(.c) u8 {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    environment.vm.mutex.lock();
    defer environment.vm.mutex.unlock();
    const target = environment.resolve(class_reference) orelse return 0;
    if (target != .class) return 0;
    if (reference == null) return 1;
    var class = objectClass(environment, environment.resolve(reference) orelse return 0);
    while (class) |value| : (class = value.parent) {
        if (value == target.class) return 1;
    }
    return 0;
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
            reference.?.destroy(environment.vm.allocator);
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
    const object = environment.resolve(reference) orelse return null;
    const result = vm.allocator.create(Reference) catch {
        environment.pending = .out_of_memory;
        return null;
    };
    result.* = .{ .object = object };
    vm.globals.append(vm.allocator, result) catch {
        vm.allocator.destroy(result);
        environment.pending = .out_of_memory;
        return null;
    };
    object.retain();
    return result;
}

fn deleteGlobal(handle: *EnvironmentHandle, reference: ?*Reference) callconv(.c) void {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    const vm = environment.vm;
    vm.mutex.lock();
    defer vm.mutex.unlock();
    for (vm.globals.items, 0..) |entry, index| {
        if (entry == reference) {
            vm.globals.swapRemove(index).destroy(vm.allocator);
            return;
        }
    }
}

fn sameObject(handle: *EnvironmentHandle, a: ?*Reference, b: ?*Reference) callconv(.c) u8 {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    if (a == null or b == null) return @intFromBool(a == b);
    environment.vm.mutex.lock();
    defer environment.vm.mutex.unlock();
    const first = environment.resolve(a) orelse return 0;
    const second = environment.resolve(b) orelse return 0;
    return @intFromBool(switch (first) {
        .class => |class| second == .class and class == second.class,
        .string => |string| second == .string and string == second.string,
        .instance => |instance| second == .instance and instance == second.instance,
    });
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
    const object = environment.resolve(result);
    if (object) |value| value.retain();
    defer if (object) |value| value.release(environment.vm.allocator);
    environment.clearLocals(start);
    return environment.local(object orelse return null);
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
    const object = environment.resolve(reference) orelse return -1;
    if (object != .class) return -1;
    const class = object.class;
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
    const object = environment.resolve(reference) orelse return -1;
    if (object != .class) return -1;
    const class = object.class;
    for (class.methods) |*method| method.function = null;
    return 0;
}

fn exceptionCheck(handle: *EnvironmentHandle) callconv(.c) u8 {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    return @intFromBool(environment.pending != null);
}

fn localString(environment: *Environment, string: *String) ?*Reference {
    return environment.local(.{ .string = string }) orelse {
        string.destroy(environment.vm.allocator);
        return null;
    };
}

fn newString(handle: *EnvironmentHandle, units: ?[*]const u16, length: i32) callconv(.c) ?*Reference {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    if (length < 0 or (units == null and length != 0)) {
        environment.pending = .invalid_argument;
        return null;
    }
    const string = String.create(environment.vm.allocator, if (units) |data| data[0..@intCast(length)] else &.{}) catch {
        environment.pending = .out_of_memory;
        return null;
    };
    return localString(environment, string);
}

fn newStringUtf(handle: *EnvironmentHandle, text: [*:0]const u8) callconv(.c) ?*Reference {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    const string = String.fromModified(environment.vm.allocator, std.mem.span(text)) catch |err| {
        environment.pending = if (err == error.InvalidModifiedUtf8) .invalid_argument else .out_of_memory;
        return null;
    };
    return localString(environment, string);
}

fn resolveString(environment: *Environment, reference: ?*Reference) ?*String {
    if (environment.resolve(reference)) |object| {
        if (object == .string) return object.string;
    }
    environment.pending = .invalid_argument;
    return null;
}

fn stringLength(handle: *EnvironmentHandle, reference: *Reference) callconv(.c) i32 {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    environment.vm.mutex.lock();
    defer environment.vm.mutex.unlock();
    const string = resolveString(environment, reference) orelse return 0;
    return @intCast(string.units.len);
}

fn stringUtfLength(handle: *EnvironmentHandle, reference: *Reference) callconv(.c) i32 {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    environment.vm.mutex.lock();
    defer environment.vm.mutex.unlock();
    const string = resolveString(environment, reference) orelse return 0;
    return @intCast(string.utf.len);
}

fn pinString(environment: *Environment, reference: *Reference, utf: bool, copied: ?*u8) ?*String {
    environment.vm.mutex.lock();
    defer environment.vm.mutex.unlock();
    const string = resolveString(environment, reference) orelse return null;
    environment.leases.append(environment.vm.allocator, .{ .string = string, .utf = utf }) catch {
        environment.pending = .out_of_memory;
        return null;
    };
    string.retain();
    if (copied) |output| output.* = 0;
    return string;
}

fn stringChars(handle: *EnvironmentHandle, reference: *Reference, copied: ?*u8) callconv(.c) ?[*]const u16 {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    return (pinString(environment, reference, false, copied) orelse return null).units.ptr;
}

fn stringUtfChars(handle: *EnvironmentHandle, reference: *Reference, copied: ?*u8) callconv(.c) ?[*:0]const u8 {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    return (pinString(environment, reference, true, copied) orelse return null).utf.ptr;
}

fn unpinString(environment: *Environment, reference: *Reference, address: usize, utf: bool) void {
    environment.vm.mutex.lock();
    defer environment.vm.mutex.unlock();
    const string = resolveString(environment, reference) orelse return;
    const expected = if (utf) @intFromPtr(string.utf.ptr) else @intFromPtr(string.units.ptr);
    if (address != expected) return;
    for (environment.leases.items, 0..) |lease, index| {
        if (lease.string == string and lease.utf == utf) {
            _ = environment.leases.swapRemove(index);
            string.release(environment.vm.allocator);
            return;
        }
    }
}

fn releaseStringChars(handle: *EnvironmentHandle, reference: *Reference, chars: [*]const u16) callconv(.c) void {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    unpinString(environment, reference, @intFromPtr(chars), false);
}

fn releaseStringUtfChars(handle: *EnvironmentHandle, reference: *Reference, chars: [*:0]const u8) callconv(.c) void {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    unpinString(environment, reference, @intFromPtr(chars), true);
}

fn stringRegion(environment: *Environment, reference: *Reference, start: i32, length: i32) ?[]const u16 {
    const string = resolveString(environment, reference) orelse return null;
    if (start < 0 or length < 0 or start > string.units.len or length > string.units.len - @as(usize, @intCast(start))) {
        environment.pending = .string_bounds;
        return null;
    }
    return string.units[@intCast(start)..][0..@intCast(length)];
}

fn getStringRegion(handle: *EnvironmentHandle, reference: *Reference, start: i32, length: i32, output: [*]u16) callconv(.c) void {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    environment.vm.mutex.lock();
    defer environment.vm.mutex.unlock();
    const units = stringRegion(environment, reference, start, length) orelse return;
    @memcpy(output[0..units.len], units);
}

fn getStringUtfRegion(handle: *EnvironmentHandle, reference: *Reference, start: i32, length: i32, output: [*]u8) callconv(.c) void {
    const environment: *Environment = @fieldParentPtr("functions", handle);
    environment.vm.mutex.lock();
    defer environment.vm.mutex.unlock();
    const units = stringRegion(environment, reference, start, length) orelse return;
    _ = strings.encode(units, output);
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

// Unsupported JNI entries remain null until their Android contracts are implemented.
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
    entries[27] = @ptrCast(&allocateObject);
    entries[31] = @ptrCast(&getObjectClass);
    entries[32] = @ptrCast(&isInstanceOf);
    entries[163] = @ptrCast(&newString);
    entries[164] = @ptrCast(&stringLength);
    entries[165] = @ptrCast(&stringChars);
    entries[166] = @ptrCast(&releaseStringChars);
    entries[167] = @ptrCast(&newStringUtf);
    entries[168] = @ptrCast(&stringUtfLength);
    entries[169] = @ptrCast(&stringUtfChars);
    entries[170] = @ptrCast(&releaseStringUtfChars);
    entries[215] = @ptrCast(&registerNatives);
    entries[216] = @ptrCast(&unregisterNatives);
    entries[219] = @ptrCast(&getVm);
    entries[220] = @ptrCast(&getStringRegion);
    entries[221] = @ptrCast(&getStringUtfRegion);
    entries[224] = @ptrCast(&stringChars);
    entries[225] = @ptrCast(&releaseStringChars);
    entries[228] = @ptrCast(&exceptionCheck);
    break :table entries;
};
