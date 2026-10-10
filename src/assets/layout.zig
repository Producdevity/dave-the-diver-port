const std = @import("std");
const bundle = @import("bundle.zig");

// Android 1.0.35 restaurant ingredient previews.
pub const restaurant_menu_name = "e7dca61c25c8dbd17e842298f16429e5.bundle";
pub const restaurant_menu_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "c73bdf8f4cc2dae28c0d474a2889bc1d68eba6247253b7ade9b5119c86ae578c") catch unreachable;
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
    _ = std.fmt.hexToBytes(&bytes, "14edd6e31aad132879acae247b6b13107bbc517fdc7bec54b86e2fe7f479b2ea") catch unreachable;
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
    _ = std.fmt.hexToBytes(&bytes, "353a0eff6066ede595ade3b66d60c9bd13755625596d96524d605545b885d514") catch unreachable;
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
    word(277208, 0x42500000, 0x42b40000),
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
    _ = std.fmt.hexToBytes(&bytes, "6f152a587ec00ca4078adfca7680c2d9778550e5c9fa21099c2d249e54287d2a") catch unreachable;
    break :hash bytes;
};
pub const inventory_changes = [_]bundle.Change{
    word(812820, 0x00000000, 0x3f800000),
    word(812836, 0x403fffc4, 0x00000000),
    word(812844, 0x4160001e, 0x43160000),
    word(812852, 0x3f000000, 0x3f800000),
    word(1500900, 0x43040000, 0x43700000),
    word(1640356, 0x41b00000, 0x41c00000),
    word(1640360, 0x41b00000, 0x41c00000),
    word(1640368, 0x00000001, 0x00000000),
    word(1640372, 0x41800000, 0x41c00000),
    word(1640376, 0x41a00000, 0x41c00000),
    word(1640404, 0xc1200000, 0x00000000),
    word(2038084, 0x00000000, 0x3f800000),
    word(2038100, 0x403fffc4, 0x00000000),
    word(2038108, 0x4160001e, 0x43160000),
    word(2038116, 0x3f000000, 0x3f800000),
    word(2386740, 0x43040000, 0x43700000),
    word(3002676, 0x41b00000, 0x41c00000),
    word(3002680, 0x41b00000, 0x41c00000),
    word(3002688, 0x00000001, 0x00000000),
    word(3002692, 0x41800000, 0x41c00000),
    word(3002696, 0x41a00000, 0x41c00000),
    word(3002724, 0xc1200000, 0x00000000),
    word(3388756, 0x00000000, 0x3f800000),
    word(3388772, 0x403fffc4, 0x00000000),
    word(3388780, 0x4160001e, 0x43160000),
    word(3388788, 0x3f000000, 0x3f800000),
    word(3392164, 0x43040000, 0x43700000),
    word(3500212, 0x41b00000, 0x41c00000),
    word(3500216, 0x41b00000, 0x41c00000),
    word(3500224, 0x00000001, 0x00000000),
    word(3500228, 0x41800000, 0x41c00000),
    word(3500232, 0x41a00000, 0x41c00000),
    word(3500260, 0xc1200000, 0x00000000),
};

pub fn applyInventory(allocator: std.mem.Allocator, source: std.fs.File, output: std.fs.File) !void {
    try bundle.patch(allocator, source, output, inventory_hash, &inventory_changes);
}

pub const roboto_name = "72838f8119d3733ea796b1b2608719fb.bundle";
pub const roboto_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "bbc03ffe0d8c81090e0525d3070db57b738ed9c771c187a7f2f1fef32ade252c") catch unreachable;
    break :hash bytes;
};
// Match the Roboto TTF's 2400-unit line height at 32 points and 2048 units/em.
pub const roboto_changes = [_]bundle.Change{
    number(9660600, 50.0, 37.5),
    number(9993832, 50.0, 37.5),
};

pub fn applyRoboto(allocator: std.mem.Allocator, source: std.fs.File, output: std.fs.File) !void {
    try bundle.patch(allocator, source, output, roboto_hash, &roboto_changes);
}

pub const title_name = "f2ab152a90f2533f928b282a0f30b5db.bundle";
pub const title_changes = [_]bundle.Change{
    number(24426408, 0.5, 0.0),
    number(24426412, 0.2, 0.0),
    number(24426416, 0.5, 1.0),
    number(24426420, 0.2, 1.0),
    number(24426428, -216.0, 0.0),
    number(24426432, 1920.0, 0.0),
    number(24426436, 1080.0, 0.0),
    number(24426444, 0.0, 0.5),
};

pub const guide_name = "d1406149de3bb2d6c44e087f5d4c96af.bundle";
pub const guide_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "3a9b70ab3c89f0c88c4f0f1d8f8a5d43af2a5bc83d6ff8824cae30a54c2a6353") catch unreachable;
    break :hash bytes;
};
pub const guide_changes = [_]bundle.Change{
    number(216944, -414.0, -454.0),
    number(248556, 664.0, 792.0),
    number(251704, 0.0, 64.0),
    number(251712, 0.0, -128.0),
};

pub fn applyGuide(allocator: std.mem.Allocator, source: std.fs.File, output: std.fs.File) !void {
    try bundle.patchAndStripTypes(allocator, source, output, guide_hash, &guide_changes);
}

pub const results_name = "d9bea7adfc96ce8055feff3e091663a1.bundle";
pub const results_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "d139fbadd0fcbd2b9a24c5674a41bbc73536703814ab357438b319753af6606a") catch unreachable;
    break :hash bytes;
};

pub const mission_name = "facec91d23f468c7d8a18d0d6892fad4.bundle";
pub const mission_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "0a6b90db1f85d46ffeabc961ee407e2568f9f396649330b1f596d0463df0680c") catch unreachable;
    break :hash bytes;
};
pub const mission_changes = [_]bundle.Change{
    number(9023420, 1.0, 2.0),
    number(9023424, 1.0, 2.0),
};

pub fn applyMission(allocator: std.mem.Allocator, source: std.fs.File, output: std.fs.File) !void {
    try bundle.patchAndStripTypes(allocator, source, output, mission_hash, &mission_changes);
}

pub const hud_name = "2d89176e3c1ff855b792cf7922800ac1.bundle";
pub const hud_hash = hash: {
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, "66c813ccad569fdb0b3b95c63b2b394be11c12fc46b436a5eb4c96a340eec05e") catch unreachable;
    break :hash bytes;
};
// Android 1.0.35 mission panels, depth and carry-weight labels.
pub const hud_changes = [_]bundle.Change{
    number(1868952, 1.0, 1.8),
    number(1868956, 1.0, 1.8),
    number(2395972, 100.0, 20.0),
    word(2477560, 0xffbb976e, 0xffffffff),
    word(2477564, 0x3edcdcdd, 0x3f800000),
    word(2477568, 0x3f179798, 0x3f800000),
    word(2477572, 0x3f3bbbbc, 0x3f800000),
    // The mission switch restores opacity when automatic fading is disabled.
    .{ .offset = 4466944, .before = "\x01", .after = "\x00" },
    number(5461560, 1.21875, 2.25),
    number(5461564, 1.21875, 2.25),
    number(5963880, 1.5, 2.25),
    number(5963884, 1.5, 2.25),
    number(5963948, 160.0, 490.0),
    number(5963952, 32.0, 54.0),
    word(7641476, 0xffe5b986, 0xffffffff),
    word(7641480, 0x3f068687, 0x3f800000),
    word(7641484, 0x3f39b9ba, 0x3f800000),
    word(7641488, 0x3f65e5e6, 0x3f800000),
    word(10351364, 0xffe5b986, 0xffffffff),
    word(10351368, 0x3f068687, 0x3f800000),
    word(10351372, 0x3f39b9ba, 0x3f800000),
    word(10351376, 0x3f65e5e6, 0x3f800000),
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

// Android 1.0.35 results prefab: readable record labels and a two-line ingredients heading.
pub const results_changes = [_]bundle.Change{
    number(724020, 16.0, 24.0),
    number(724024, 16.0, 24.0),
    word(724032, 1, 0),
    number(724036, 1.0, 24.0),
    number(724040, 16.0, 24.0),
    number(758132, 16.0, 24.0),
    number(758136, 16.0, 24.0),
    word(758144, 1, 0),
    number(758148, 1.0, 24.0),
    number(758152, 16.0, 24.0),
    number(803932, 100.0, 160.0),
    number(1453504, 16.0, 24.0),
    number(1453508, 16.0, 24.0),
    word(1453516, 1, 0),
    number(1453520, 1.0, 24.0),
    number(1453524, 16.0, 24.0),
    number(1467364, 16.0, 24.0),
    number(1467368, 16.0, 24.0),
    word(1467376, 1, 0),
    number(1467380, 1.0, 24.0),
    number(1467384, 16.0, 24.0),
    number(1509420, 72.0, 160.0),
    number(1531512, -135.0, -209.0),
    number(1531520, 275.0, 414.0),
    word(1583576, 0xffffe8ac, 0xffffffff),
    word(1583580, 0x3f2cacad, 0x3f800000),
    word(1583584, 0x3f68e8e9, 0x3f800000),
    number(1583720, 20.0, 32.0),
    number(1583724, 20.0, 32.0),
    number(1583736, 1.0, 32.0),
    number(1583740, 40.0, 32.0),
    number(1811244, 100.0, 160.0),
    number(2044328, 1.0, 1.4),
    number(2044332, 1.0, 1.4),
    number(2044436, 0.0, 45.0),
    number(2044440, 624.0, 900.0),
    word(2049660, 0xffccae58, 0xffffffff),
    word(2049664, 0x3eb03bc9, 0x3f800000),
    word(2049668, 0x3f2eb7ca, 0x3f800000),
    word(2049672, 0x3f4d4874, 0x3f800000),
    number(2127668, 30.0, 70.0),
    number(2178420, 16.0, 24.0),
    number(2178424, 16.0, 24.0),
    word(2178432, 1, 0),
    number(2178436, 1.0, 24.0),
    number(2178440, 16.0, 24.0),
    number(2229800, 36.0, 48.0),
    number(2238568, -135.0, -209.0),
    number(2238576, 275.0, 414.0),
    number(2242988, 91.259766, -80.0),
    number(2478564, 16.0, 24.0),
    number(2478568, 16.0, 24.0),
    word(2478576, 1, 0),
    number(2478580, 1.0, 24.0),
    number(2478584, 16.0, 24.0),
    number(2598188, 100.0, 160.0),
    number(2655212, 100.0, 160.0),
    number(2706164, 50.0, 40.0),
    number(2706172, -250.0, -200.0),
    number(2707208, 140.0, 209.0),
    number(2707216, 275.0, 414.0),
    number(2932840, 140.0, 209.0),
    number(2932848, 275.0, 414.0),
    number(3119676, -452.0, -280.0),
    number(3119680, 54.0, 70.0),
    number(3158844, 560.0, 836.0),
    number(3183060, 36.0, 144.0),
    number(3186456, 15.55, 24.0),
    number(3186460, 16.0, 24.0),
    word(3186468, 1, 0),
    number(3186472, 1.0, 24.0),
    number(3186476, 16.0, 24.0),
    number(3224568, 140.0, 209.0),
    number(3224576, 275.0, 414.0),
    number(3330140, 140.0, 209.0),
    number(3330148, 275.0, 414.0),
    number(3396476, 100.0, 160.0),
    word(3397000, 0xffffe8ac, 0xffffffff),
    word(3397004, 0x3f2cacad, 0x3f800000),
    word(3397008, 0x3f68e8e9, 0x3f800000),
    number(3397144, 20.0, 32.0),
    number(3397148, 20.0, 32.0),
    number(3397160, 1.0, 32.0),
    number(3397164, 40.0, 32.0),
    number(3607020, 560.0, 836.0),
    number(3627580, 72.0, 160.0),
    number(3643864, -135.0, -209.0),
    number(3643872, 270.0, 414.0),
    number(3664220, 100.0, 160.0),
    number(3669420, 36.0, 144.0),
    word(3678956, 0xffccae58, 0xffffffff),
    word(3678960, 0x3eb0b0b1, 0x3f800000),
    word(3678964, 0x3f2eaeaf, 0x3f800000),
    word(3678968, 0x3f4ccccd, 0x3f800000),
    number(3694200, -135.0, -209.0),
    number(3694208, 275.0, 414.0),
    number(3717708, 36.0, 48.0),
    number(3778848, 16.0, 24.0),
    number(3778852, 16.0, 24.0),
    word(3778860, 1, 0),
    number(3778864, 1.0, 24.0),
    number(3778868, 16.0, 24.0),
    number(3862868, 50.0, 40.0),
    number(3863948, 160.0, 480.0),
};

pub const scene_banks = [_]struct { name: []const u8, hash: [32]u8, changes: []const bundle.Change }{
    .{ .name = "be2f279a7770773a0b40e2affc558ab0.bundle", .hash = value: {
        var bytes: [32]u8 = undefined;
        _ = std.fmt.hexToBytes(&bytes, "601ed5a768334e4ae057c122ad594ddced0abd6819b570ffba0e1e3ec555e000") catch unreachable;
        break :value bytes;
    }, .changes = &.{
        word(389868, 0x43400000, 0x43d20000),
        word(461720, 0x430c0000, 0x43c80000),
        word(727076, 0xc2700000, 0xc32e0000),
        word(730728, 0x430c0000, 0x43c80000),
        word(734724, 0x43400000, 0x43d20000),
        word(855444, 0xc2700000, 0xc32e0000),
        word(865004, 0x43400000, 0x43d20000),
        word(971620, 0x43400000, 0x43d20000),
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
        _ = std.fmt.hexToBytes(&bytes, "e54e2dd81b97003007e5852a7a60caa98f8506b6e1db08cbdaba55b20fddc4e3") catch unreachable;
        break :value bytes;
    }, .changes = &.{
        word(1960172, 0x41f00000, 0x42080000),
        word(1960176, 0x41f00000, 0x42080000),
        word(1960188, 0x41800000, 0x42080000),
        word(1960192, 0x41a00000, 0x42080000),
        word(3570552, 0x42800000, 0x42e00000),
        word(3817376, 0x41900000, 0x41c00000),
        word(3817380, 0x41900000, 0x41c00000),
        word(3817392, 0x3f800000, 0x41c00000),
        word(3817396, 0x42200000, 0x41c00000),
        word(3929244, 0x42a00000, 0x435c0000),
        word(5754996, 0x42c80000, 0x42a00000),
        word(6114624, 0x41900000, 0x41c00000),
        word(6114628, 0x41900000, 0x41c00000),
        word(6114640, 0x3f800000, 0x41c00000),
        word(6114644, 0x42200000, 0x41c00000),
        word(6282208, 0x41900000, 0x41c00000),
        word(6282212, 0x41900000, 0x41c00000),
        word(6282224, 0x3f800000, 0x41c00000),
        word(6282228, 0x42200000, 0x41c00000),
        word(6541424, 0x41900000, 0x41c00000),
        word(6541428, 0x41a00000, 0x41c00000),
        word(6541440, 0x3f800000, 0x41c00000),
        word(6541444, 0x42200000, 0x41c00000),
        word(7226236, 0x42a00000, 0x435c0000),
        word(7649192, 0x41400000, 0x00000000),
        word(7649200, 0x42c80000, 0x42b80000),
        word(7778284, 0x42a00000, 0x435c0000),
        word(8081980, 0x42a00000, 0x435c0000),
        word(8369020, 0x42a00000, 0x435c0000),
        word(8919488, 0x41900000, 0x41c00000),
        word(8919492, 0x41900000, 0x41c00000),
        word(8919504, 0x3f800000, 0x41c00000),
        word(8919508, 0x42200000, 0x41c00000),
    } },
};

comptime {
    var end: u64 = 0;
    for (results_changes) |change| {
        if (change.offset < end) @compileError("Result layout patches must be ordered and disjoint");
        end = change.offset + change.before.len;
    }
}
