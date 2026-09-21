const std = @import("std");
const elf = @import("elf.zig");
const c = @cImport({
    @cInclude("pthread.h");
});

pub const Entry = struct {
    image: ?elf.Image,
    path: [:0]const u8,
    scope: std.ArrayListUnmanaged(*Entry) = .{},
    state: enum { registered, loading, ready, failed } = .registered,
    references: usize = 0,
};

pub const AddressInfo = extern struct {
    file: ?[*:0]const u8 = null,
    base: ?*anyopaque = null,
    symbol: ?[*:0]const u8 = null,
    symbol_address: ?*anyopaque = null,
};

// Configuration and the external resolver must outlive the set. Images stay
// resident until deinit, after all guest workers and JNI callbacks have stopped.
pub const Set = struct {
    allocator: std.mem.Allocator,
    external: elf.Resolver,
    external_libraries: []const []const u8,
    mutex: c.pthread_mutex_t,
    entries: std.ArrayListUnmanaged(*Entry) = .{},
    initialized: std.ArrayListUnmanaged(*Entry) = .{},
    started: bool = false,
    stopping: bool = false,
    finalizing: bool = false,
    load_depth: usize = 0,
    iterations: usize = 0,
    additions: u64 = 0,

    pub fn create(allocator: std.mem.Allocator, external: elf.Resolver, external_libraries: []const []const u8) !*Set {
        const self = try allocator.create(Set);
        errdefer allocator.destroy(self);
        self.* = .{ .allocator = allocator, .external = external, .external_libraries = external_libraries, .mutex = undefined };
        var attr: c.pthread_mutexattr_t = undefined;
        if (c.pthread_mutexattr_init(&attr) != 0) return error.LibraryMutexFailed;
        defer _ = c.pthread_mutexattr_destroy(&attr);
        if (c.pthread_mutexattr_settype(&attr, c.PTHREAD_MUTEX_RECURSIVE) != 0 or
            c.pthread_mutex_init(&self.mutex, &attr) != 0) return error.LibraryMutexFailed;
        return self;
    }

    pub fn add(self: *Set, path: []const u8) !void {
        self.lock();
        defer self.unlock();
        if (self.started) return error.LibrarySetStarted;
        var image = try elf.Image.open(path);
        errdefer image.close();
        const name = image.soname orelse return error.MissingLibrarySoname;
        if (name.len == 0 or std.mem.indexOfScalar(u8, name, '/') != null) return error.InvalidLibrarySoname;
        if (self.find(name) != null or self.find(path) != null or self.isExternal(name)) return error.DuplicateLibrary;
        const owned_path = try self.allocator.dupeZ(u8, path);
        errdefer self.allocator.free(owned_path);
        const entry = try self.allocator.create(Entry);
        errdefer self.allocator.destroy(entry);
        entry.* = .{ .image = image, .path = owned_path };
        try self.initialized.ensureTotalCapacity(self.allocator, self.entries.items.len + 1);
        try self.entries.append(self.allocator, entry);
    }

    pub fn open(self: *Set, name: []const u8) !*Entry {
        return self.acquire(name, false);
    }

    pub fn openLoaded(self: *Set, name: []const u8) !*Entry {
        return self.acquire(name, true);
    }

    fn acquire(self: *Set, name: []const u8, no_load: bool) !*Entry {
        self.lock();
        defer self.unlock();
        if (self.stopping) return error.LibrarySetStopping;
        const entry = self.find(name) orelse if (self.isExternal(name)) try self.externalEntry(name) else return error.UnknownLibrary;
        if (no_load and entry.state != .ready and !(entry.state == .loading and entry.image.?.initialized))
            return error.LibraryNotLoaded;
        self.started = true;
        self.load_depth += 1;
        defer self.load_depth -= 1;
        try self.load(entry);
        if (entry.references == std.math.maxInt(usize)) return error.LibraryReferenceOverflow;
        entry.references += 1;
        return entry;
    }

    pub fn close(self: *Set, handle: *Entry) !void {
        self.lock();
        defer self.unlock();
        const entry = try self.check(handle);
        if (entry.references == 0) return error.LibraryHandleClosed;
        entry.references -= 1;
    }

    pub fn symbol(self: *Set, handle: *Entry, name: [:0]const u8) !?usize {
        self.lock();
        defer self.unlock();
        const entry = try self.check(handle);
        if (entry.references == 0) return error.LibraryHandleClosed;
        if (entry.image) |*image| {
            if (try image.findExport(name)) |address| return address;
        }
        return self.lookupScope(entry, name);
    }

    pub fn addressInfo(self: *Set, address: usize) ?AddressInfo {
        self.lock();
        defer self.unlock();
        for (self.entries.items) |entry| {
            const image = if (entry.image) |*value| value else continue;
            if (!image.linked) continue;
            const base = @intFromPtr(image.mapping.ptr);
            if (address < base) continue;
            const offset = address - base;
            var contained = false;
            for (image.headers[0..image.header_count]) |segment| {
                if (segment.p_type == std.elf.PT_LOAD and offset >= segment.p_vaddr and
                    offset - segment.p_vaddr < segment.p_memsz)
                {
                    contained = true;
                    break;
                }
            }
            if (!contained) continue;
            var result: AddressInfo = .{ .file = entry.path.ptr, .base = @ptrFromInt(base) };
            for (image.symbols) |item| {
                if (item.st_shndx == std.elf.SHN_UNDEF or item.st_shndx == std.elf.SHN_ABS or
                    item.st_info & 0xf == std.elf.STT_TLS or offset < item.st_value or
                    offset - item.st_value >= item.st_size) continue;
                const name = image.symbolName(item) catch continue;
                result.symbol = name.ptr;
                result.symbol_address = @ptrFromInt(base + item.st_value);
                break;
            }
            return result;
        }
        return null;
    }

    pub fn beginIteration(self: *Set) struct { count: usize, additions: u64 } {
        self.lock();
        defer self.unlock();
        self.iterations += 1;
        return .{ .count = self.entries.items.len, .additions = self.additions };
    }

    pub fn iterationEntry(self: *Set, index: usize) ?*Entry {
        self.lock();
        defer self.unlock();
        const entry = self.entries.items[index];
        return if (entry.image != null and entry.image.?.linked) entry else null;
    }

    pub fn endIteration(self: *Set) void {
        self.lock();
        defer self.unlock();
        std.debug.assert(self.iterations != 0);
        self.iterations -= 1;
    }

    pub fn deinit(self: *Set) !void {
        self.lock();
        const result = self.finish();
        self.unlock();
        try result;
        std.debug.assert(c.pthread_mutex_destroy(&self.mutex) == 0);
        self.allocator.destroy(self);
    }

    fn finish(self: *Set) !void {
        if (self.load_depth != 0 or self.finalizing or self.iterations != 0) return error.LibraryLifecycleActive;
        for (self.entries.items) |entry| {
            if (entry.references != 0) return error.LibraryHandlesOpen;
        }
        self.stopping = true;
        self.finalizing = true;
        defer self.finalizing = false;
        var index = self.initialized.items.len;
        while (index != 0) {
            index -= 1;
            const image = &self.initialized.items[index].image.?;
            if (!image.finalized) try image.finalize();
        }
        for (self.entries.items) |entry| {
            if (entry.image) |*image| image.close();
            entry.scope.deinit(self.allocator);
            self.allocator.free(entry.path);
            self.allocator.destroy(entry);
        }
        self.entries.deinit(self.allocator);
        self.initialized.deinit(self.allocator);
    }

    fn load(self: *Set, entry: *Entry) anyerror!void {
        switch (entry.state) {
            .ready => return,
            .failed => return error.LibraryLoadFailed,
            .loading => return if (entry.image.?.initialized) {} else error.CyclicLibraryDependency,
            .registered => {},
        }
        entry.state = .loading;
        errdefer entry.state = .failed;
        try self.appendDependencies(entry, entry);
        var index: usize = 0;
        while (index < entry.scope.items.len) : (index += 1) {
            try self.appendDependencies(entry, entry.scope.items[index]);
        }
        var dependencies = entry.image.?.dependencies();
        while (try dependencies.next()) |name| {
            if (self.find(name)) |dependency| try self.load(dependency);
        }
        var context = Context{ .set = self, .entry = entry };
        try entry.image.?.link(.{ .context = &context, .lookup = lookup });
        self.additions +%= 1;
        try entry.image.?.initialize();
        self.initialized.appendAssumeCapacity(entry);
        entry.state = .ready;
    }

    fn appendDependencies(self: *Set, root: *Entry, parent: *Entry) !void {
        var dependencies = parent.image.?.dependencies();
        while (try dependencies.next()) |name| {
            if (self.isExternal(name)) continue;
            const dependency = self.find(name) orelse return error.UnknownLibraryDependency;
            if (std.mem.indexOfScalar(*Entry, root.scope.items, dependency) == null)
                try root.scope.append(self.allocator, dependency);
        }
    }

    const Context = struct { set: *Set, entry: *Entry };

    fn lookup(context: ?*anyopaque, name: [:0]const u8) ?usize {
        const value: *Context = @ptrCast(@alignCast(context.?));
        return value.set.lookupScope(value.entry, name) catch null;
    }

    fn lookupScope(self: *Set, entry: *Entry, name: [:0]const u8) !?usize {
        for (entry.scope.items) |dependency| {
            if (try dependency.image.?.findExport(name)) |address| return address;
        }
        return self.external.lookup(self.external.context, name);
    }

    fn find(self: *Set, name: []const u8) ?*Entry {
        for (self.entries.items) |entry| {
            if (std.mem.eql(u8, entry.path, name) or
                (entry.image != null and std.mem.eql(u8, entry.image.?.soname.?, name))) return entry;
        }
        return null;
    }

    fn isExternal(self: *Set, name: []const u8) bool {
        for (self.external_libraries) |library| {
            if (std.mem.eql(u8, library, name)) return true;
        }
        return false;
    }

    fn externalEntry(self: *Set, name: []const u8) !*Entry {
        const path = try self.allocator.dupeZ(u8, name);
        errdefer self.allocator.free(path);
        const entry = try self.allocator.create(Entry);
        errdefer self.allocator.destroy(entry);
        // Configured external libraries are resident in the resolver's host runtime.
        entry.* = .{ .image = null, .path = path, .state = .ready };
        try self.entries.append(self.allocator, entry);
        return entry;
    }

    fn check(self: *Set, handle: *Entry) !*Entry {
        for (self.entries.items) |entry| {
            if (entry == handle) return entry;
        }
        return error.InvalidLibraryHandle;
    }

    fn lock(self: *Set) void {
        std.debug.assert(c.pthread_mutex_lock(&self.mutex) == 0);
    }

    fn unlock(self: *Set) void {
        std.debug.assert(c.pthread_mutex_unlock(&self.mutex) == 0);
    }
};
