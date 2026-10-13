const std = @import("std");

pub fn Cache(comptime capacity: usize, comptime name_limit: usize) type {
    return struct {
        const Self = @This();
        const Entry = struct {
            name: [name_limit]u8 = undefined,
            length: usize = 0,
            address: ?usize = null,
        };
        mutex: std.Thread.Mutex = .{},
        entries: [capacity]Entry = @splat(.{}),

        pub fn reset(self: *Self) void {
            self.mutex.lock();
            defer self.mutex.unlock();
            self.entries = @splat(.{});
        }

        pub fn resolve(self: *Self, name: [:0]const u8, context: anytype, comptime resolver: anytype) ?usize {
            if (name.len == 0 or name.len > name_limit) return resolver(context, name);
            const first = std.hash.Fnv1a_64.hash(name) % capacity;
            self.mutex.lock();
            const slot = self.find(name, first);
            if (slot) |index| {
                if (self.entries[index].address) |address| {
                    self.mutex.unlock();
                    return address;
                }
            }
            self.mutex.unlock();
            const address = resolver(context, name) orelse return null;
            self.mutex.lock();
            defer self.mutex.unlock();
            if (self.find(name, first)) |index| {
                const entry = &self.entries[index];
                if (entry.address) |existing| return existing;
                @memcpy(entry.name[0..name.len], name);
                entry.length = name.len;
                entry.address = address;
            }
            return address;
        }

        fn find(self: *Self, name: []const u8, first: usize) ?usize {
            for (0..capacity) |offset| {
                const index = (first + offset) % capacity;
                const entry = &self.entries[index];
                if (entry.address == null or std.mem.eql(u8, entry.name[0..entry.length], name)) return index;
            }
            return null;
        }
    };
}

const Fixture = struct {
    calls: std.atomic.Value(usize) = std.atomic.Value(usize).init(0),
    address: usize = 123,
    available: bool = true,

    fn resolve(self: *Fixture, name: [:0]const u8) ?usize {
        _ = self.calls.fetchAdd(1, .monotonic);
        return if (self.available) self.address + std.hash.Fnv1a_64.hash(name) % 1000 else null;
    }
};

test "successful addresses own their names and reset between runtimes" {
    var cache: Cache(8, 16) = .{};
    var fixture: Fixture = .{};
    var name = [_:0]u8{ 'a', 'p', 'i' };
    const address = cache.resolve(&name, &fixture, Fixture.resolve);
    name[0] = 'x';
    try std.testing.expectEqual(address, cache.resolve("api", &fixture, Fixture.resolve));
    try std.testing.expectEqual(@as(usize, 1), fixture.calls.load(.monotonic));
    fixture.address += 1000;
    cache.reset();
    try std.testing.expectEqual(address.? + 1000, cache.resolve("api", &fixture, Fixture.resolve).?);
}

test "missing, oversized and full-cache lookups preserve the resolver" {
    var cache: Cache(2, 8) = .{};
    var fixture: Fixture = .{ .available = false };
    try std.testing.expectEqual(null, cache.resolve("late", &fixture, Fixture.resolve));
    fixture.available = true;
    try std.testing.expect(cache.resolve("late", &fixture, Fixture.resolve) != null);
    _ = cache.resolve("other", &fixture, Fixture.resolve);
    for ([_][:0]const u8{ "third", "a long symbol", "" }) |name| {
        const expected = Fixture.resolve(&fixture, name);
        try std.testing.expectEqual(expected, cache.resolve(name, &fixture, Fixture.resolve));
        try std.testing.expectEqual(expected, cache.resolve(name, &fixture, Fixture.resolve));
    }
    const calls = fixture.calls.load(.monotonic);
    _ = cache.resolve("late", &fixture, Fixture.resolve);
    try std.testing.expectEqual(calls, fixture.calls.load(.monotonic));
}

test "concurrent hits retain distinct addresses" {
    const Worker = struct {
        fn run(cache: *Cache(8, 16), fixture: *Fixture) void {
            for (0..10000) |_| {
                for ([_][:0]const u8{ "first", "second", "third" }) |name| {
                    const expected = fixture.address + std.hash.Fnv1a_64.hash(name) % 1000;
                    std.debug.assert(cache.resolve(name, fixture, Fixture.resolve).? == expected);
                }
            }
        }
    };
    var cache: Cache(8, 16) = .{};
    var fixture: Fixture = .{};
    var workers: [4]std.Thread = undefined;
    for (&workers) |*worker| worker.* = try std.Thread.spawn(.{}, Worker.run, .{ &cache, &fixture });
    for (workers) |worker| worker.join();
    try std.testing.expect(fixture.calls.load(.monotonic) <= 12);
}
