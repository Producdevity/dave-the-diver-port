const catalogue = @import("catalogue.zig");
const std = @import("std");
pub fn append(allocator: std.mem.Allocator, source: std.fs.File, output: std.fs.File) !void {
    try catalogue.appendAliases(allocator, source, output, string_type, &aliases);
}
pub const string_type: u32 = 9802388;
pub const aliases = [_]catalogue.Alias{
    .{ .key = "PortMaster/PhoneDependencies", .internal = "Assets/Contents/PlayContents/Phone/Phone_Common/Prefabs/DavePhoneGroup.prefab[DavePhoneGroup]", .location = 5326779, .count = 361, .dependencies = &.{
        1013675, 1355722, 1374312, 983624,  1103192, 1498968, 1049132, 1104146,
        1228681, 1236313, 993323,  1515345, 1349203, 960410,  1481637, 940058,
        1114004, 1049768, 1195927, 1429167, 1236154, 1487520, 923999,  1368906,
        1169056, 1004930, 1453017, 1400229, 951983,  1539990, 1017650, 1112573,
        1147394, 1094447, 1415811, 1406430, 1528065, 941966,  1156813, 1401342,
        1228204, 946100,  1210873, 1455243, 1114958, 1232497, 1373835, 1410246,
        1439184, 1379082, 1286239, 1503420, 1394187, 1120046, 940853,  1075049,
        1003499, 1185910, 1053425, 1286875, 958184,  1051358, 994277,  1446657,
        1459854, 1309771, 1113845, 1533789, 1292122, 937991,  1383375, 986645,
        997934,  1338550, 1411041, 1532040, 1080296, 1034981, 1176211, 1549848,
        1031960, 1340776, 1149022, 1358094, 1004135, 1238698, 1493880, 1116071,
        1522341, 1247602, 1177006, 1158880, 1248397,
    } },
    .{ .key = "PortMaster/PauseDependencies", .internal = "Assets/Contents/PlayContents/Ingame/00_InGame_Common/Prefabs/UI/PausePanel.prefab[PausePanel]", .location = 4342090, .count = 340, .dependencies = &.{
        949598,  1406430, 1055015, 976151,  1195927, 1103192, 1358094, 1394187,
        1410246, 1374312, 1228681, 1168738, 1498968, 1478457, 1094447, 993323,
        1349203, 1524090, 1487520, 1114958, 1109393, 1147394, 1411041, 1532040,
        1176211, 1338550, 1149022,
    } },
};
