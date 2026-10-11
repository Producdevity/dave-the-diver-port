const std = @import("std");
const bundle = @import("object_recipe.zig");
pub const Edit = struct { id: i64, class: i32, size: u32, parts: []const bundle.Part };
pub const name = "b6c18c087d4279be068270d3da3e7753.bundle";
pub const original_objects: usize = 2;
pub const keep = [_]u16{ 0, 1 };
pub const edits = [_]Edit{
    .{ .id = -6690377131929256741, .class = 114, .size = 1132, .parts = &.{
        .{ .copy = .{ .offset = 0, .length = 48 } },
        .{ .literal = "\x04\x00\x00\x00" },
        .{ .copy = .{ .offset = 172, .length = 20 } },
        .{ .copy = .{ .offset = 192, .length = 20 } },
        .{ .copy = .{ .offset = 212, .length = 20 } },
        .{ .copy = .{ .offset = 892, .length = 20 } },
    } },
    .{ .id = 1, .class = 142, .size = 1052, .parts = &.{
        .{ .copy = .{ .offset = 0, .length = 44 } },
        .{ .literal = "\x06\x00\x00\x00" },
        .{ .copy = .{ .offset = 48, .length = 12 } },
        .{ .copy = .{ .offset = 84, .length = 12 } },
        .{ .copy = .{ .offset = 96, .length = 12 } },
        .{ .copy = .{ .offset = 108, .length = 12 } },
        .{ .copy = .{ .offset = 336, .length = 12 } },
        .{ .copy = .{ .offset = 708, .length = 12 } },
        .{ .copy = .{ .offset = 720, .length = 68 } },
        .{ .literal = "\x06" },
        .{ .copy = .{ .offset = 789, .length = 263 } },
    } },
};
pub const hash = value: {
    var out: [32]u8 = undefined;
    _ = std.fmt.hexToBytes(&out, "2b49dc2a52d50944b3e1dced12b3dd3c06a22783f72afaa60d1a44b7cf1e8c7c") catch unreachable;
    break :value out;
};
pub const Binding = struct { index: u8, key: u32 };
pub const bindings = [_]Binding{
    .{ .index = 0, .key = 1076289072 },
    .{ .index = 1, .key = 1076289128 },
    .{ .index = 2, .key = 1076289371 },
    .{ .index = 3, .key = 1076289617 },
    .{ .index = 4, .key = 1076289861 },
    .{ .index = 5, .key = 1076290102 },
    .{ .index = 9, .key = 1076290159 },
    .{ .index = 10, .key = 1076042444 },
    .{ .index = 11, .key = 1076300872 },
    .{ .index = 12, .key = 1076042512 },
    .{ .index = 13, .key = 1076392440 },
    .{ .index = 14, .key = 1076301409 },
    .{ .index = 15, .key = 1076301629 },
    .{ .index = 16, .key = 1076301552 },
    .{ .index = 17, .key = 1076289016 },
    .{ .index = 18, .key = 1076392613 },
    .{ .index = 19, .key = 1076326629 },
    .{ .index = 20, .key = 1076290558 },
    .{ .index = 21, .key = 1076290489 },
    .{ .index = 22, .key = 1076290418 },
    .{ .index = 23, .key = 1076301097 },
    .{ .index = 24, .key = 1076300727 },
    .{ .index = 25, .key = 1076300586 },
    .{ .index = 26, .key = 1076300802 },
    .{ .index = 27, .key = 1076301481 },
    .{ .index = 28, .key = 1076300246 },
    .{ .index = 29, .key = 1076302693 },
    .{ .index = 30, .key = 1076301904 },
    .{ .index = 31, .key = 1076301971 },
    .{ .index = 32, .key = 1076367402 },
    .{ .index = 33, .key = 1076367468 },
    .{ .index = 34, .key = 1076368073 },
    .{ .index = 35, .key = 1076302415 },
    .{ .index = 36, .key = 1076302548 },
    .{ .index = 37, .key = 1076326716 },
    .{ .index = 38, .key = 1076301839 },
    .{ .index = 39, .key = 1076301337 },
    .{ .index = 40, .key = 1076369929 },
    .{ .index = 41, .key = 1076369268 },
    .{ .index = 43, .key = 1076368772 },
    .{ .index = 44, .key = 1076289497 },
    .{ .index = 45, .key = 1076289743 },
    .{ .index = 46, .key = 1076289983 },
    .{ .index = 47, .key = 1076290285 },
    .{ .index = 48, .key = 1076300657 },
    .{ .index = 49, .key = 1076301699 },
    .{ .index = 50, .key = 1076301769 },
    .{ .index = 51, .key = 1076289189 },
    .{ .index = 52, .key = 1076289252 },
    .{ .index = 53, .key = 1076289314 },
};
