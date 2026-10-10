const catalogue = @import("catalogue.zig");
const std = @import("std");
pub fn append(allocator: std.mem.Allocator, source: std.fs.File, output: std.fs.File) !void {
    try catalogue.appendAliases(allocator, source, output, string_type, &aliases);
}
pub const string_type: u32 = 9816736;
pub const aliases = [_]catalogue.Alias{
    .{ .key = "PortMaster/PhoneDependencies", .internal = "Assets/Contents/PlayContents/Phone/Phone_Common/Prefabs/DavePhoneGroup.prefab[DavePhoneGroup]", .location = 5341715, .count = 361, .dependencies = &.{
        1015090, 1358091, 1376840, 985039,  1104766, 1501496, 1050547, 1105720,
        1230573, 1238205, 994738,  1518032, 1351572, 961825,  1484165, 941473,
        1115578, 1051183, 1197660, 1431695, 1238046, 1490048, 925255,  1371275,
        1170630, 1006345, 1455545, 1402757, 953398,  1542677, 1019065, 1114147,
        1148968, 1096021, 1418339, 1408958, 1530752, 943381,  1158387, 1403870,
        1230096, 947515,  1212765, 1457771, 1116532, 1234389, 1376204, 1412774,
        1441712, 1381610, 1288449, 1505948, 1396715, 1121620, 942268,  1076623,
        1004914, 1187643, 1054840, 1289085, 959599,  1052773, 995692,  1449185,
        1462382, 1311981, 1115419, 1536476, 1294332, 939406,  1385903, 988060,
        999349,  1340919, 1413569, 1534727, 1081870, 1036396, 1177785, 1552535,
        1033375, 1343145, 1150596, 1360463, 1005550, 1240590, 1496408, 1117645,
        1525028, 1249653, 1178580, 1160454, 1250448,
    } },
    .{ .key = "PortMaster/PauseDependencies", .internal = "Assets/Contents/PlayContents/Ingame/00_InGame_Common/Prefabs/UI/PausePanel.prefab[PausePanel]", .location = 4344777, .count = 340, .dependencies = &.{
        951013,  1408958, 1056430, 977566,  1197660, 1104766, 1360463, 1396715,
        1412774, 1376840, 1230573, 1170312, 1501496, 1480985, 1096021, 994738,
        1351572, 1526777, 1490048, 1116532, 1110967, 1148968, 1413569, 1534727,
        1177785, 1340919, 1150596,
    } },
};
