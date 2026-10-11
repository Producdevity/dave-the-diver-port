const std = @import("std");
const bundle = @import("bundle.zig");
pub const banks = [_]struct { name: []const u8, hash: []const u8, fonts: []const bundle.Font }{
    .{ .name = "72838f8119d3733ea796b1b2608719fb.bundle", .hash = "935a01f1bac98cf1cfff25423a352fad1e67efe95665e1556df0b71e1dedee93", .fonts = &.{
        .{ .data = 296600, .length = 8716392, .size_offset = 27324, .original_size = 8716662, .tail = 182, .digest = hash("d1961be1161ea1be08496c920862d06ea5c23a757628f4fd69368de1d9f51bed") },
        .{ .data = 9546328, .length = 113928, .size_offset = 28212, .original_size = 114054, .tail = 38, .digest = hash("f1ef93fe21539223fd980c826185a8e219891e8c6b2a06f2f17ad2c23abd4d24") },
        .{ .data = 9997228, .length = 46508, .size_offset = 28788, .original_size = 47578, .tail = 210, .digest = hash("2796b22f68e8669addf5d0a6127e834ee269200d3ef577b9f7903f7fab172d1a") },
        .{ .data = 10045192, .length = 61496, .size_offset = 28860, .original_size = 61622, .tail = 38, .digest = hash("9b6ced9099976c5a389298353428af9bbf3ffc48603585d9957b060368088381") },
        .{ .data = 10767192, .length = 127488, .size_offset = 29916, .original_size = 127614, .tail = 38, .digest = hash("6e2ec5c5f89e4ce302bb93b46cb7cc336236501de17348e284878914c5e0e723") },
        .{ .data = 10899536, .length = 45584, .size_offset = 30252, .original_size = 46494, .tail = 46, .digest = hash("c67bcf722fe14b5b4cf17b5e9b0241d988e2f134a326c01457cf8f7afd8f62d8") },
        .{ .data = 11245192, .length = 113996, .size_offset = 31068, .original_size = 114122, .tail = 38, .digest = hash("8463d8ebc5f437432176c88953230ce144cde20f26f80ea5a0ad1ab2223dce4a") },
        .{ .data = 11380588, .length = 8508580, .size_offset = 31284, .original_size = 8508714, .tail = 42, .digest = hash("9c62ceb174d7529ae4a7f2071f6531991cfadbc2f1897910b48ba951a580ac57") },
    } },
    .{ .name = "c7ce5c0dad76b6167a26f33b515447b4.bundle", .hash = "a8b4242a5af72ff0f54000d106416320a58a5dcdb6920f6139049979ed442116", .fonts = &.{
        .{ .data = 240584, .length = 4691408, .size_offset = 23788, .original_size = 4691678, .tail = 182, .digest = hash("57a3c947fcf6264e71b82ce9ac6b011083260d6152261612b2529bc3758e95b9") },
        .{ .data = 4947268, .length = 1031296, .size_offset = 23908, .original_size = 1031750, .tail = 50, .digest = hash("b69f4dea7c95ee485bcf3d6211f176557fe74ae6b42f0faa83c35e591c7b37d0") },
        .{ .data = 6722856, .length = 5942628, .size_offset = 24436, .original_size = 5942898, .tail = 182, .digest = hash("0ec69b757289fe2a8245424f0fb2f5d3f5bf2e98cf239d9ab4545544cd525f65") },
        .{ .data = 12666092, .length = 4564460, .size_offset = 24508, .original_size = 4564594, .tail = 42, .digest = hash("60e284e97da331e6aca7f4a82bc64f0dcedd7215baf6d80f3e42e368d544f89d") },
        .{ .data = 17631092, .length = 1007404, .size_offset = 24652, .original_size = 1007990, .tail = 182, .digest = hash("d8c12c2345045493643ee5707cd7971d551c1fd3f630b75eca2198902df80de8") },
        .{ .data = 18638780, .length = 5788004, .size_offset = 24676, .original_size = 5788138, .tail = 42, .digest = hash("0bf34a98c9a41a8f6a0ce4a4ae29aebec222992b306756fb4121d9aef024e836") },
    } },
    .{ .name = "datapack.unity3d", .hash = "c8840a793ad9149edd7347f4683585f86162c3e38ad731a1719f9ae043348b8b", .fonts = &.{
        .{ .data = 15642600, .length = 1849660, .size_offset = 48316, .original_size = 1849818, .tail = 70, .digest = hash("f9d94836452b48dcba805d71afee36502bac440900bc0e659382cc84dc447306") },
        .{ .data = 17492420, .length = 936816, .size_offset = 48340, .original_size = 936942, .tail = 42, .digest = hash("950272dc7af1fb7cdd4c33f74f0619256b9ac84d5d3815f1c295b590bd2243e2") },
        .{ .data = 18429372, .length = 4090624, .size_offset = 48364, .original_size = 4090762, .tail = 46, .digest = hash("dba922273abc1314d108d14622d10d63980ff7efb9a0053c1e51fe39644b733b") },
        .{ .data = 22520136, .length = 8716392, .size_offset = 48388, .original_size = 8716662, .tail = 182, .digest = hash("d1961be1161ea1be08496c920862d06ea5c23a757628f4fd69368de1d9f51bed") },
        .{ .data = 31266964, .length = 1031296, .size_offset = 48436, .original_size = 1031750, .tail = 50, .digest = hash("b69f4dea7c95ee485bcf3d6211f176557fe74ae6b42f0faa83c35e591c7b37d0") },
        .{ .data = 32347164, .length = 5788004, .size_offset = 48508, .original_size = 5788138, .tail = 42, .digest = hash("0bf34a98c9a41a8f6a0ce4a4ae29aebec222992b306756fb4121d9aef024e836") },
        .{ .data = 38154984, .length = 61496, .size_offset = 48556, .original_size = 61622, .tail = 38, .digest = hash("9b6ced9099976c5a389298353428af9bbf3ffc48603585d9957b060368088381") },
        .{ .data = 38216624, .length = 90056, .size_offset = 48580, .original_size = 90198, .tail = 46, .digest = hash("0a42f6706d3752445644d2f751d0fa684f22da1516d71391ac6626250a79c7a0") },
        .{ .data = 38306824, .length = 81192, .size_offset = 48604, .original_size = 81330, .tail = 50, .digest = hash("ab5f7798ce9d05aa09380fce2142b11690ba3216a73208954f87c6c63a035102") },
        .{ .data = 38388168, .length = 113928, .size_offset = 48628, .original_size = 114054, .tail = 38, .digest = hash("f1ef93fe21539223fd980c826185a8e219891e8c6b2a06f2f17ad2c23abd4d24") },
        .{ .data = 38502232, .length = 4691408, .size_offset = 48652, .original_size = 4691678, .tail = 182, .digest = hash("57a3c947fcf6264e71b82ce9ac6b011083260d6152261612b2529bc3758e95b9") },
        .{ .data = 43193912, .length = 5942628, .size_offset = 48676, .original_size = 5942898, .tail = 182, .digest = hash("0ec69b757289fe2a8245424f0fb2f5d3f5bf2e98cf239d9ab4545544cd525f65") },
        .{ .data = 49136820, .length = 201744, .size_offset = 48700, .original_size = 201870, .tail = 42, .digest = hash("650133ebb2ed77c56b4a96d2b849e746e10c2e35e0caddf08acc11287861ab96") },
        .{ .data = 49339012, .length = 1007404, .size_offset = 48724, .original_size = 1007990, .tail = 182, .digest = hash("d8c12c2345045493643ee5707cd7971d551c1fd3f630b75eca2198902df80de8") },
        .{ .data = 50346700, .length = 4564460, .size_offset = 48748, .original_size = 4564594, .tail = 42, .digest = hash("60e284e97da331e6aca7f4a82bc64f0dcedd7215baf6d80f3e42e368d544f89d") },
        .{ .data = 54912076, .length = 46508, .size_offset = 48772, .original_size = 47578, .tail = 210, .digest = hash("2796b22f68e8669addf5d0a6127e834ee269200d3ef577b9f7903f7fab172d1a") },
        .{ .data = 54959660, .length = 46508, .size_offset = 48796, .original_size = 47578, .tail = 210, .digest = hash("2796b22f68e8669addf5d0a6127e834ee269200d3ef577b9f7903f7fab172d1a") },
        .{ .data = 55027060, .length = 117072, .size_offset = 48844, .original_size = 117214, .tail = 58, .digest = hash("089bdaac95caeed25a8392a6f0606328d009473119f1c7465b642d5cebe5320c") },
        .{ .data = 55163884, .length = 8508580, .size_offset = 48892, .original_size = 8508714, .tail = 42, .digest = hash("9c62ceb174d7529ae4a7f2071f6531991cfadbc2f1897910b48ba951a580ac57") },
        .{ .data = 63673376, .length = 45584, .size_offset = 48916, .original_size = 46494, .tail = 46, .digest = hash("c67bcf722fe14b5b4cf17b5e9b0241d988e2f134a326c01457cf8f7afd8f62d8") },
        .{ .data = 63719088, .length = 713768, .size_offset = 48940, .original_size = 713886, .tail = 38, .digest = hash("e685f5d95790621557297a12e20b77a8bf42b7f77a55fc1f0d42c069313c054f") },
    } },
};

fn hash(comptime value: []const u8) [32]u8 {
    @setEvalBranchQuota(32768);
    var bytes: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&bytes, value) catch unreachable;
    return bytes;
}
