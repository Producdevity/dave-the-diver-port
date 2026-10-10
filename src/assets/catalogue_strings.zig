const std = @import("std");

pub fn read(file: std.fs.File, pointer: u32, destination: []u8) ![]u8 {
    const size = (try std.posix.fstat(file.handle)).size;
    if (size < 32 or size > 32 * 1024 * 1024 or destination.len > 2048) return error.InvalidCatalogue;
    var nodes: [128]u32 = undefined;
    var count: usize = 0;
    var next = pointer;
    if (pointer & 0x40000000 != 0) {
        while (next != 0xffffffff) {
            if (count == nodes.len) return error.InvalidCatalogue;
            var bytes: [8]u8 = undefined;
            const at = next & 0x3fffffff;
            if (at > size - 8 or try file.preadAll(&bytes, at) != bytes.len) return error.InvalidCatalogue;
            nodes[count] = std.mem.readInt(u32, bytes[0..4], .little);
            count += 1;
            next = std.mem.readInt(u32, bytes[4..8], .little);
        }
    } else {
        nodes[0] = pointer;
        count = 1;
    }
    var used: usize = 0;
    while (count != 0) {
        count -= 1;
        const node = nodes[count];
        const at = node & 0x3fffffff;
        if (node == 0xffffffff or node & 0x40000000 != 0 or at < 4 or at > size) return error.InvalidCatalogue;
        var length: [4]u8 = undefined;
        if (try file.preadAll(&length, at - 4) != length.len) return error.InvalidCatalogue;
        const bytes = std.mem.readInt(u32, &length, .little);
        const stride: u32 = if (node & 0x80000000 != 0) 2 else 1;
        if (bytes % stride != 0 or bytes > size - at or bytes / stride > destination.len - used) return error.InvalidCatalogue;
        var encoded: [4096]u8 = undefined;
        if (bytes > encoded.len or try file.preadAll(encoded[0..bytes], at) != bytes) return error.InvalidCatalogue;
        for (0..bytes / stride) |index| {
            const character = encoded[index * stride];
            if (character < 32 or character > 126 or (stride == 2 and encoded[index * 2 + 1] != 0)) return error.InvalidCatalogue;
            destination[used] = character;
            used += 1;
        }
        if (count != 0) {
            if (used == destination.len) return error.InvalidCatalogue;
            destination[used] = '/';
            used += 1;
        }
    }
    return destination[0..used];
}
