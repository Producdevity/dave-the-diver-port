const std = @import("std");
const bundle = @import("bundle.zig");

// Android 1.0.41 restaurant ingredient previews.
pub const restaurant_menu_name = "e7dca61c25c8dbd17e842298f16429e5.bundle";
pub const restaurant_menu_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "0254de91ff056c611707fcece28ff7914605dd7e1daf2e4893c2e3b62276f8da") catch unreachable;
    break :hash bytes;
};
pub const restaurant_menu_changes = [_]bundle.Change{
    word(500512, 0x41c00000, 0x42980000),
    word(549008, 0x41800000, 0x41c00000),
    word(549012, 0x41600000, 0x41c00000),
    word(549020, 0x00000001, 0x00000000),
    word(549024, 0x00000000, 0x41c00000),
    word(549028, 0x41800000, 0x41c00000),
    word(549888, 0x41b00000, 0x42100000),
    word(558912, 0x41800000, 0x41c00000),
    word(558916, 0x41600000, 0x41c00000),
    word(558924, 0x00000001, 0x00000000),
    word(558928, 0x00000000, 0x41c00000),
    word(558932, 0x41800000, 0x41c00000),
    word(591488, 0x41b00000, 0x42100000),
    word(594096, 0x41c00000, 0x42980000),
    word(661072, 0x41800000, 0x41c00000),
    word(661076, 0x41600000, 0x41c00000),
    word(661084, 0x00000001, 0x00000000),
    word(661088, 0x00000000, 0x41c00000),
    word(661092, 0x41800000, 0x41c00000),
    word(677636, 0xc0c00000, 0x41000000),
    word(692224, 0x41c00000, 0x42980000),
    word(710548, 0x43200000, 0x43d20000),
    word(710552, 0x42300000, 0x43100000),
    word(784932, 0x41700000, 0x41a00000),
    word(784936, 0x41800000, 0x41a00000),
    word(784948, 0x3f800000, 0x41a00000),
    word(784952, 0x42200000, 0x41a00000),
    word(819524, 0x41700000, 0x41a00000),
    word(819528, 0x41700000, 0x41a00000),
    word(819540, 0x3f800000, 0x41a00000),
    word(819544, 0x42200000, 0x41a00000),
    word(898176, 0x41b00000, 0x42100000),
    word(1045684, 0x43200000, 0x43d20000),
    word(1045688, 0x42300000, 0x43100000),
    word(1153652, 0xc0c00000, 0x41000000),
    word(1203044, 0x43200000, 0x43d20000),
    word(1203048, 0x42300000, 0x43100000),
    word(1255296, 0x41b00000, 0x42100000),
    word(1284820, 0x41700000, 0x41a00000),
    word(1284824, 0x41700000, 0x41a00000),
    word(1284836, 0x3f800000, 0x41a00000),
    word(1284840, 0x42200000, 0x41a00000),
    word(1297536, 0x41800000, 0x41c00000),
    word(1297540, 0x41800000, 0x41c00000),
    word(1297548, 0x00000001, 0x00000000),
    word(1297552, 0x00000000, 0x41c00000),
    word(1297556, 0x41800000, 0x41c00000),
    word(1301324, 0x43240000, 0x43d40000),
    word(1313092, 0x41700000, 0x41a00000),
    word(1313096, 0x41700000, 0x41a00000),
    word(1313108, 0x3f800000, 0x41a00000),
    word(1313112, 0x42200000, 0x41a00000),
    word(1347492, 0xc0c00000, 0x41000000),
    word(1422304, 0x41c00000, 0x42980000),
    word(1490180, 0x43200000, 0x43d20000),
    word(1490184, 0x42300000, 0x43100000),
    word(1503764, 0xc0c00000, 0x41000000),
};

pub const equipment_name = "f59bdb38c70c97db7764de89fdca3c46.bundle";
pub const equipment_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "7a7bc3547c2411c801f0f23528f31bc1ad69fc7ed1d4bdc1738a222b06f41a84") catch unreachable;
    break :hash bytes;
};
pub const equipment_changes = [_]bundle.Change{
    word(666352, 0x41f00000, 0x42280000),
    word(714240, 0x41f00000, 0x42280000),
    word(874528, 0x00000000, 0x00000001),
    word(1013764, 0x41b00000, 0x41f00000),
    word(1013768, 0x41900000, 0x41f00000),
    word(1013780, 0x41800000, 0x41f00000),
    word(1013784, 0x41b00000, 0x41f00000),
    word(1052832, 0x00000000, 0x00000001),
    word(1066768, 0x41f00000, 0x42280000),
    word(1110208, 0x41f00000, 0x42280000),
    word(1352068, 0x41b00000, 0x41f00000),
    word(1352072, 0x41900000, 0x41f00000),
    word(1352084, 0x41800000, 0x41f00000),
    word(1352088, 0x41b00000, 0x41f00000),
    word(1373792, 0x41f00000, 0x42280000),
    word(1399060, 0x41b00000, 0x41f00000),
    word(1399064, 0x41800000, 0x41f00000),
    word(1399076, 0x41900000, 0x41f00000),
    word(1399080, 0x41b00000, 0x41f00000),
    word(1441988, 0x41b00000, 0x41f00000),
    word(1441992, 0x41b00000, 0x41f00000),
    word(1442000, 0x00000000, 0x00000001),
    word(1442004, 0x41900000, 0x41f00000),
    word(1442008, 0x41b00000, 0x41f00000),
    word(1672964, 0x41b00000, 0x41f00000),
    word(1672968, 0x41800000, 0x41f00000),
    word(1672980, 0x41900000, 0x41f00000),
    word(1672984, 0x41b00000, 0x41f00000),
    word(1764096, 0x41f00000, 0x42280000),
    word(1793796, 0x41b00000, 0x41f00000),
    word(1793800, 0x41800000, 0x41f00000),
    word(1793812, 0x41800000, 0x41f00000),
    word(1793816, 0x41b00000, 0x41f00000),
    word(1825172, 0x41b00000, 0x41f00000),
    word(1825176, 0x41800000, 0x41f00000),
    word(1825188, 0x41900000, 0x41f00000),
    word(1825192, 0x41b00000, 0x41f00000),
    word(1829904, 0x41f00000, 0x42280000),
};

pub fn applyEquipment(allocator: std.mem.Allocator, source: std.fs.File, output: std.fs.File) !void {
    try bundle.patchAndStripTypes(allocator, source, output, equipment_hash, &equipment_changes);
}

pub const phone_name = "3663988ba0cc829fd100e15be90e8b83.bundle";
pub const phone_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "074b9c653c6f47e9a0543df15b000e1056fd0fec29ed9b68e77e6a8bf5e3fcf1") catch unreachable;
    break :hash bytes;
};
// The shared app cell uses the existing Roboto preset and its language overrides.
pub const phone_changes = [_]bundle.Change{
    word(245608, 0x3f4ccccd, 0x3f666666),
    word(245612, 0x3f19999a, 0x3f800000),
    word(245768, 0xa8249893, 0x6b34c0b7),
    word(245772, 0xce6852ee, 0xbdb68d7b),
    word(245952, 0x41f00000, 0x42200000),
    word(245956, 0x41f00000, 0x42200000),
    word(245968, 0x00000000, 0x42200000),
    word(245972, 0x41f00000, 0x42200000),
    word(246000, 0xc2200000, 0x00000000),
    word(248404, 0x42e00000, 0x42c80000),
    word(248408, 0x42e00000, 0x42c80000),
    word(277208, 0x42600000, 0x42b40000),
    word(277212, 0x41a00000, 0x43080000),
    word(277216, 0x42400000, 0x42d00000),
    word(277276, 0x00000001, 0x00000000),
    word(277280, 0x00000000, 0x00000002),
    word(277284, 0x00000000, 0x2f3276ee),
    word(277288, 0x00000000, 0xb3a96a69),
};

pub fn applyPhone(allocator: std.mem.Allocator, source: std.fs.File, output: std.fs.File) !void {
    try bundle.patchAndStripTypes(allocator, source, output, phone_hash, &phone_changes);
}

pub const inventory_name = "0e5a36648f276b215c77c0277eb1cd4c.bundle";
pub const inventory_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "bec3934180c3ad2cef67d099e8396446b607c6d4b89c7c07c99e60af6356a810") catch unreachable;
    break :hash bytes;
};
pub const inventory_changes = [_]bundle.Change{
    word(823876, 0x00000000, 0x3f800000),
    word(823892, 0x403fffc4, 0x00000000),
    word(823900, 0x4160001e, 0x43160000),
    word(823908, 0x3f000000, 0x3f800000),
    word(1514452, 0x43040000, 0x43700000),
    word(1654932, 0x41b00000, 0x41c00000),
    word(1654936, 0x41b00000, 0x41c00000),
    word(1654944, 0x00000001, 0x00000000),
    word(1654948, 0x0, 0x41c00000),
    word(1654952, 0x41b00000, 0x41c00000),
    word(1654980, 0xc1200000, 0x00000000),
    word(2056100, 0x00000000, 0x3f800000),
    word(2056116, 0x403fffc4, 0x00000000),
    word(2056124, 0x4160001e, 0x43160000),
    word(2056132, 0x3f000000, 0x3f800000),
    word(2409860, 0x43040000, 0x43700000),
    word(3028500, 0x41b00000, 0x41c00000),
    word(3028504, 0x41b00000, 0x41c00000),
    word(3028512, 0x00000001, 0x00000000),
    word(3028516, 0x0, 0x41c00000),
    word(3028520, 0x41b00000, 0x41c00000),
    word(3028548, 0xc1200000, 0x00000000),
    word(3418068, 0x00000000, 0x3f800000),
    word(3418084, 0x403fffc4, 0x00000000),
    word(3418092, 0x4160001e, 0x43160000),
    word(3418100, 0x3f000000, 0x3f800000),
    word(3422036, 0x43040000, 0x43700000),
    word(3530836, 0x41b00000, 0x41c00000),
    word(3530840, 0x41b00000, 0x41c00000),
    word(3530848, 0x00000001, 0x00000000),
    word(3530852, 0x0, 0x41c00000),
    word(3530856, 0x41b00000, 0x41c00000),
    word(3530884, 0xc1200000, 0x00000000),
};

pub fn applyInventory(allocator: std.mem.Allocator, source: std.fs.File, output: std.fs.File) !void {
    try bundle.patch(allocator, source, output, inventory_hash, &inventory_changes);
}

pub const title_name = "f2ab152a90f2533f928b282a0f30b5db.bundle";
pub const title_changes = [_]bundle.Change{
    number(24451448, 0.5, 0.0),
    number(24451452, 0.2, 0.0),
    number(24451456, 0.5, 1.0),
    number(24451460, 0.2, 1.0),
    number(24451468, -216.0, 0.0),
    number(24451472, 1920.0, 0.0),
    number(24451476, 1080.0, 0.0),
    number(24451484, 0.0, 0.5),
};

pub const guide_name = "d1406149de3bb2d6c44e087f5d4c96af.bundle";
pub const guide_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "a9f1612c5ce285106597a52d86a4c954462fa7c216531558f2c43830d8d69829") catch unreachable;
    break :hash bytes;
};
pub const guide_changes = [_]bundle.Change{
    number(216944, -414.0, -454.0),
    number(248556, 664.0, 792.0),
    number(251704, 0.0, 64.0),
    number(251712, 0.0, -128.0),
};

pub const results_name = "d9bea7adfc96ce8055feff3e091663a1.bundle";
pub const results_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "07b46b49086cdb0db7a5a70564c08f1443fb76625267157816994c15d1d13d1c") catch unreachable;
    break :hash bytes;
};

pub const mission_name = "facec91d23f468c7d8a18d0d6892fad4.bundle";
pub const mission_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "30df67c3d8121f5c4844d6c2ebfe47e260857db294c35d1dbb763d23604d23a9") catch unreachable;
    break :hash bytes;
};
pub const mission_changes = [_]bundle.Change{
    number(9031388, 1.0, 2.0),
    number(9031392, 1.0, 2.0),
};

pub fn applyMission(allocator: std.mem.Allocator, source: std.fs.File, output: std.fs.File) !void {
    try bundle.patchAndStripTypes(allocator, source, output, mission_hash, &mission_changes);
}

pub const hud_name = "2d89176e3c1ff855b792cf7922800ac1.bundle";
pub const hud_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "9050d93c84dc6f455ac3b888218d54d03e7b8466bfe919f07675d9a1f58049fc") catch unreachable;
    break :hash bytes;
};
// Android 1.0.41 mission panels, depth and carry-weight labels.
pub const hud_changes = [_]bundle.Change{
    number(1869032, 1.0, 1.8),
    number(1869036, 1.0, 1.8),
    number(2396052, 100.0, 20.0),
    word(2477640, 0xffbb976e, 0xffffffff),
    word(2477644, 0x3edcdcdd, 0x3f800000),
    word(2477648, 0x3f179798, 0x3f800000),
    word(2477652, 0x3f3bbbbc, 0x3f800000),
    // The mission switch restores opacity when automatic fading is disabled.
    .{ .offset = 4467216, .before = "\x01", .after = "\x00" },
    number(5461848, 1.21875, 2.25),
    number(5461852, 1.21875, 2.25),
    number(5964168, 1.5, 2.25),
    number(5964172, 1.5, 2.25),
    number(5964236, 160.0, 490.0),
    number(5964240, 32.0, 54.0),
    word(7641812, 0xffe5b986, 0xffffffff),
    word(7641816, 0x3f068687, 0x3f800000),
    word(7641820, 0x3f39b9ba, 0x3f800000),
    word(7641824, 0x3f65e5e6, 0x3f800000),
    word(10351636, 0xffe5b986, 0xffffffff),
    word(10351640, 0x3f068687, 0x3f800000),
    word(10351644, 0x3f39b9ba, 0x3f800000),
    word(10351648, 0x3f65e5e6, 0x3f800000),
};

pub fn applyHud(allocator: std.mem.Allocator, source: std.fs.File, output: std.fs.File) !void {
    try bundle.patch(allocator, source, output, hud_hash, &hud_changes);
}

pub fn apply(allocator: std.mem.Allocator, source: std.fs.File, output: std.fs.File) !void {
    try bundle.patch(allocator, source, output, results_hash, &results_changes);
}

fn word(comptime offset: u64, comptime before: u32, comptime after: u32) bundle.Change {
    const Bytes = struct {
        const old = encode(before);
        const new = encode(after);
    };
    return .{ .offset = offset, .before = &Bytes.old, .after = &Bytes.new };
}

fn encode(value: u32) [4]u8 {
    var bytes: [4]u8 = undefined;
    std.mem.writeInt(u32, &bytes, value, .little);
    return bytes;
}

fn number(comptime offset: u64, comptime before: f32, comptime after: f32) bundle.Change {
    return word(offset, @bitCast(before), @bitCast(after));
}

// Android 1.0.41 results prefab: readable record labels and a two-line ingredients heading.
pub const results_changes = [_]bundle.Change{
    number(733844, 16.0, 24.0),
    number(733848, 16.0, 24.0),
    word(733856, 1, 0),
    number(733860, 1.0, 24.0),
    number(733864, 16.0, 24.0),
    number(767956, 16.0, 24.0),
    number(767960, 16.0, 24.0),
    word(767968, 1, 0),
    number(767972, 1.0, 24.0),
    number(767976, 16.0, 24.0),
    number(814140, 100.0, 160.0),
    number(1465744, 16.0, 24.0),
    number(1465748, 16.0, 24.0),
    word(1465756, 1, 0),
    number(1465760, 1.0, 24.0),
    number(1465764, 16.0, 24.0),
    number(1479748, 16.0, 24.0),
    number(1479752, 16.0, 24.0),
    word(1479760, 1, 0),
    number(1479764, 1.0, 24.0),
    number(1479768, 16.0, 24.0),
    number(1521916, 72.0, 160.0),
    number(1544296, -135.0, -209.0),
    number(1544304, 275.0, 414.0),
    word(1597976, 0xffffe8ac, 0xffffffff),
    word(1597980, 0x3f2cacad, 0x3f800000),
    word(1597984, 0x3f68e8e9, 0x3f800000),
    number(1598120, 20.0, 32.0),
    number(1598124, 20.0, 32.0),
    number(1598136, 1.0, 32.0),
    number(1598140, 40.0, 32.0),
    number(1827900, 100.0, 160.0),
    number(2062312, 1.0, 1.4),
    number(2062316, 1.0, 1.4),
    number(2062420, 0.0, 45.0),
    number(2062424, 624.0, 900.0),
    word(2067644, 0xffccae58, 0xffffffff),
    word(2067648, 0x3eb03bc9, 0x3f800000),
    word(2067652, 0x3f2eb7ca, 0x3f800000),
    word(2067656, 0x3f4d4874, 0x3f800000),
    number(2146628, 30.0, 70.0),
    number(2198356, 16.0, 24.0),
    number(2198360, 16.0, 24.0),
    word(2198368, 1, 0),
    number(2198372, 1.0, 24.0),
    number(2198376, 16.0, 24.0),
    number(2250040, 36.0, 48.0),
    number(2258824, -135.0, -209.0),
    number(2258832, 275.0, 414.0),
    number(2263244, 91.259766, -80.0),
    number(2501812, 16.0, 24.0),
    number(2501816, 16.0, 24.0),
    word(2501824, 1, 0),
    number(2501828, 1.0, 24.0),
    number(2501832, 16.0, 24.0),
    number(2622140, 100.0, 160.0),
    number(2679404, 100.0, 160.0),
    number(2730628, 50.0, 40.0),
    number(2730636, -250.0, -200.0),
    number(2731672, 140.0, 209.0),
    number(2731680, 275.0, 414.0),
    number(2958088, 140.0, 209.0),
    number(2958096, 275.0, 414.0),
    number(3145084, -452.0, -280.0),
    number(3145088, 54.0, 70.0),
    number(3184524, 560.0, 836.0),
    number(3208820, 36.0, 144.0),
    number(3212216, 15.55, 24.0),
    number(3212220, 16.0, 24.0),
    word(3212228, 1, 0),
    number(3212232, 1.0, 24.0),
    number(3212236, 16.0, 24.0),
    number(3250328, 140.0, 209.0),
    number(3250336, 275.0, 414.0),
    number(3357660, 140.0, 209.0),
    number(3357668, 275.0, 414.0),
    number(3424012, 100.0, 160.0),
    word(3424536, 0xffffe8ac, 0xffffffff),
    word(3424540, 0x3f2cacad, 0x3f800000),
    word(3424544, 0x3f68e8e9, 0x3f800000),
    number(3424680, 20.0, 32.0),
    number(3424684, 20.0, 32.0),
    number(3424696, 1.0, 32.0),
    number(3424700, 40.0, 32.0),
    number(3635676, 560.0, 836.0),
    number(3656236, 72.0, 160.0),
    number(3672680, -135.0, -209.0),
    number(3672688, 270.0, 414.0),
    number(3693164, 100.0, 160.0),
    number(3698460, 36.0, 144.0),
    word(3707996, 0xffccae58, 0xffffffff),
    word(3708000, 0x3eb0b0b1, 0x3f800000),
    word(3708004, 0x3f2eaeaf, 0x3f800000),
    word(3708008, 0x3f4ccccd, 0x3f800000),
    number(3723512, -135.0, -209.0),
    number(3723520, 275.0, 414.0),
    number(3747244, 36.0, 48.0),
    number(3809184, 16.0, 24.0),
    number(3809188, 16.0, 24.0),
    word(3809196, 1, 0),
    number(3809200, 1.0, 24.0),
    number(3809204, 16.0, 24.0),
    number(3893636, 50.0, 40.0),
    number(3894716, 160.0, 480.0),
};

pub const controller_name = "baa63b89e2eb2021984c92801f550cdb.bundle";
pub const controller_changes = [_]bundle.Change{
    word(2255176, 0xc1300000, 0xc1d80000),
    word(2255180, 0x00000028, 0x00000060),
    word(2255184, 0x00000019, 0x0000003c),
    word(2255188, 0x42200000, 0x42c00000),
    word(2255192, 0x42200000, 0x42c00000),
    word(2255224, 0xc1300000, 0xc1d80000),
    word(2255228, 0x00000028, 0x00000060),
    word(2255232, 0x00000019, 0x0000003c),
    word(2255236, 0x42200000, 0x42c00000),
    word(2255240, 0x42200000, 0x42c00000),
    word(2255272, 0xc1300000, 0xc1d80000),
    word(2255276, 0x00000028, 0x00000060),
    word(2255280, 0x00000019, 0x0000003c),
    word(2255284, 0x42200000, 0x42c00000),
    word(2255288, 0x42200000, 0x42c00000),
    word(2255320, 0xc1300000, 0xc1d80000),
    word(2255324, 0x00000028, 0x00000060),
    word(2255328, 0x00000019, 0x0000003c),
    word(2255332, 0x42200000, 0x42c00000),
    word(2255336, 0x42200000, 0x42c00000),
    word(2255372, 0xc1300000, 0xc1d80000),
    word(2255376, 0x00000024, 0x00000060),
    word(2255380, 0x00000018, 0x0000003c),
    word(2255384, 0x42100000, 0x42c00000),
    word(2255388, 0x42100000, 0x42c00000),
    word(2255424, 0xc1300000, 0xc1d80000),
    word(2255428, 0x00000024, 0x00000060),
    word(2255432, 0x00000018, 0x0000003c),
    word(2255436, 0x42100000, 0x42c00000),
    word(2255440, 0x42100000, 0x42c00000),
    word(2255476, 0xc1200000, 0xc1d80000),
    word(2255480, 0x00000024, 0x00000060),
    word(2255484, 0x00000018, 0x0000003c),
    word(2255488, 0x42100000, 0x42c00000),
    word(2255492, 0x42100000, 0x42c00000),
    word(2255528, 0xc1100000, 0xc1d80000),
    word(2255532, 0x00000024, 0x00000060),
    word(2255536, 0x00000018, 0x0000003c),
    word(2255540, 0x42100000, 0x42c00000),
    word(2255544, 0x42100000, 0x42c00000),
    word(2255568, 0xc1700000, 0xc1d80000),
    word(2255572, 0x00000032, 0x00000060),
    word(2255576, 0x0000001e, 0x0000003c),
    word(2255580, 0x42480000, 0x42c00000),
    word(2255584, 0x42480000, 0x42c00000),
    word(2255608, 0xc1700000, 0xc1d80000),
    word(2255612, 0x00000032, 0x00000060),
    word(2255616, 0x0000001e, 0x0000003c),
    word(2255620, 0x42480000, 0x42c00000),
    word(2255624, 0x42480000, 0x42c00000),
    word(2255648, 0xc1500000, 0xc1d80000),
    word(2255652, 0x00000032, 0x00000060),
    word(2255656, 0x0000001e, 0x0000003c),
    word(2255660, 0x42480000, 0x42c00000),
    word(2255664, 0x42480000, 0x42c00000),
    word(2255688, 0xc1500000, 0xc1d80000),
    word(2255692, 0x00000032, 0x00000060),
    word(2255696, 0x0000001e, 0x0000003c),
    word(2255700, 0x42340000, 0x42c00000),
    word(2255704, 0x42340000, 0x42c00000),
    word(2255732, 0xc1100000, 0xc1d80000),
    word(2255736, 0x0000001e, 0x00000060),
    word(2255740, 0x00000014, 0x0000003c),
    word(2255744, 0x41f00000, 0x42c00000),
    word(2255748, 0x41f00000, 0x42c00000),
    word(2255776, 0xc1100000, 0xc1d80000),
    word(2255780, 0x0000001e, 0x00000060),
    word(2255784, 0x00000014, 0x0000003c),
    word(2255788, 0x41f00000, 0x42c00000),
    word(2255792, 0x41f00000, 0x42c00000),
    word(2255820, 0xc1100000, 0xc1d80000),
    word(2255824, 0x0000001e, 0x00000060),
    word(2255828, 0x00000014, 0x0000003c),
    word(2255832, 0x41f00000, 0x42c00000),
    word(2255836, 0x41f00000, 0x42c00000),
    word(2255864, 0xc1100000, 0xc1d80000),
    word(2255868, 0x0000001e, 0x00000060),
    word(2255872, 0x00000014, 0x0000003c),
    word(2255876, 0x41f00000, 0x42c00000),
    word(2255880, 0x41f00000, 0x42c00000),
    word(2255908, 0xc1200000, 0xc1d80000),
    word(2255912, 0x00000023, 0x00000060),
    word(2255916, 0x00000014, 0x0000003c),
    word(2255920, 0x420c0000, 0x42c00000),
    word(2255924, 0x420c0000, 0x42c00000),
    word(2255952, 0xc1200000, 0xc1d80000),
    word(2255956, 0x00000023, 0x00000060),
    word(2255960, 0x00000014, 0x0000003c),
    word(2255964, 0x420c0000, 0x42c00000),
    word(2255968, 0x420c0000, 0x42c00000),
    word(2255996, 0xc1200000, 0xc1d80000),
    word(2256000, 0x00000023, 0x00000060),
    word(2256004, 0x00000014, 0x0000003c),
    word(2256008, 0x420c0000, 0x42c00000),
    word(2256012, 0x420c0000, 0x42c00000),
    word(2256040, 0xc1200000, 0xc1d80000),
    word(2256044, 0x00000023, 0x00000060),
    word(2256048, 0x00000014, 0x0000003c),
    word(2256052, 0x420c0000, 0x42c00000),
    word(2256056, 0x420c0000, 0x42c00000),
};

pub const scene_banks = [_]struct { name: []const u8, hash: [32]u8, changes: []const bundle.Change }{
    .{ .name = "be2f279a7770773a0b40e2affc558ab0.bundle", .hash = value: {
        var bytes: [32]u8 = undefined;
        _ = std.fmt.hexToBytes(&bytes, "d90346e9bfd812faceb335f40b8cbf51c2a2066747da22b0174338df4f58ecad") catch unreachable;
        break :value bytes;
    }, .changes = &.{
        word(389856, 0xc3960000, 0xc3f00000),
        word(389864, 0x448fc000, 0x447a0000),
        word(389868, 0x43400000, 0x43960000),
        word(447500, 0x42400000, 0x42c00000),
        word(447504, 0x42400000, 0x42c00000),
        word(461708, 0xc1200000, 0xc2820000),
        word(461720, 0x430c0000, 0x438c0000),
        word(727072, 0xc3d20000, 0xc4020000),
        word(727076, 0xc2700000, 0xc2e40000),
        word(730716, 0x41200000, 0x42820000),
        word(730728, 0x430c0000, 0x438c0000),
        word(734724, 0x43400000, 0x43960000),
        word(855440, 0x43d20000, 0x44020000),
        word(855444, 0xc2700000, 0xc2e40000),
        word(864992, 0x43960000, 0x43f00000),
        word(865000, 0x448fc000, 0x447a0000),
        word(865004, 0x43400000, 0x43960000),
        word(930380, 0x42400000, 0x42c00000),
        word(930384, 0x42400000, 0x42c00000),
        word(971620, 0x43400000, 0x43960000),
    } },
    .{ .name = "02fa35f540bf5b653b1aca9d08ebd418.bundle", .hash = value: {
        var bytes: [32]u8 = undefined;
        _ = std.fmt.hexToBytes(&bytes, "053d57288b8eaf99b5a4cfe8ec2b170ef4bda1526e8c761545604ea9283a86d8") catch unreachable;
        break :value bytes;
    }, .changes = &.{
        word(260632, 0x00000000, 0x00000001),
        word(443980, 0x00000000, 0x00000001),
        word(460316, 0x00000000, 0x00000001),
        word(527016, 0x00000000, 0x00000001),
        word(533948, 0x00000000, 0x00000001),
        word(620404, 0x00000000, 0x00000001),
        word(1327492, 0x00000000, 0x00000001),
        word(1349056, 0x00000000, 0x00000001),
        word(1398872, 0x00000000, 0x00000001),
        word(1589988, 0x00000000, 0x00000001),
        word(1617012, 0x00000000, 0x00000001),
        word(1619024, 0x00000000, 0x00000001),
        word(2019288, 0x00000000, 0x00000001),
        word(2142344, 0x00000000, 0x00000001),
    } },
    .{ .name = "2fc30e52320ef22ece525a95a32bc21d.bundle", .hash = value: {
        var bytes: [32]u8 = undefined;
        _ = std.fmt.hexToBytes(&bytes, "45441dfe965e22bf33c3c602b20bb704475f7b8a4889e2c3746f2df44282907c") catch unreachable;
        break :value bytes;
    }, .changes = &.{
        word(1960188, 0x41c00000, 0x42080000),
        word(1960192, 0x41c00000, 0x42080000),
        word(1960204, 0x41800000, 0x42080000),
        word(1960208, 0x41a00000, 0x42080000),
        word(3570568, 0x42800000, 0x42e00000),
        word(3817392, 0x41900000, 0x41c00000),
        word(3817396, 0x41900000, 0x41c00000),
        word(3817408, 0x3f800000, 0x41c00000),
        word(3817412, 0x42200000, 0x41c00000),
        word(3929260, 0x42a00000, 0x435c0000),
        word(5755028, 0x42c80000, 0x42a00000),
        word(6114656, 0x41900000, 0x41c00000),
        word(6114660, 0x41900000, 0x41c00000),
        word(6114672, 0x3f800000, 0x41c00000),
        word(6114676, 0x42200000, 0x41c00000),
        word(6282240, 0x41900000, 0x41c00000),
        word(6282244, 0x41900000, 0x41c00000),
        word(6282256, 0x3f800000, 0x41c00000),
        word(6282260, 0x42200000, 0x41c00000),
        word(6541456, 0x41900000, 0x41c00000),
        word(6541460, 0x41a00000, 0x41c00000),
        word(6541472, 0x3f800000, 0x41c00000),
        word(6541476, 0x42200000, 0x41c00000),
        word(7226332, 0x42a00000, 0x435c0000),
        word(7649288, 0x41400000, 0x00000000),
        word(7649296, 0x42c80000, 0x42b80000),
        word(7778380, 0x42a00000, 0x435c0000),
        word(8082076, 0x42a00000, 0x435c0000),
        word(8369116, 0x42a00000, 0x435c0000),
        word(8919600, 0x41900000, 0x41c00000),
        word(8919604, 0x41900000, 0x41c00000),
        word(8919616, 0x3f800000, 0x41c00000),
        word(8919620, 0x42200000, 0x41c00000),
    } },
};

comptime {
    var end: u64 = 0;
    for (results_changes) |change| {
        if (change.offset < end) @compileError("Result layout patches must be ordered and disjoint");
        end = change.offset + change.before.len;
    }
}
