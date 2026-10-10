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
    .{ .index = 0, .key = 1076291759 },
    .{ .index = 1, .key = 1076291815 },
    .{ .index = 2, .key = 1076292058 },
    .{ .index = 3, .key = 1076292304 },
    .{ .index = 4, .key = 1076292548 },
    .{ .index = 5, .key = 1076292789 },
    .{ .index = 9, .key = 1076292846 },
    .{ .index = 10, .key = 1076045131 },
    .{ .index = 11, .key = 1076303559 },
    .{ .index = 12, .key = 1076045199 },
    .{ .index = 13, .key = 1076395127 },
    .{ .index = 14, .key = 1076304096 },
    .{ .index = 15, .key = 1076304316 },
    .{ .index = 16, .key = 1076304239 },
    .{ .index = 17, .key = 1076291703 },
    .{ .index = 18, .key = 1076395300 },
    .{ .index = 19, .key = 1076329316 },
    .{ .index = 20, .key = 1076293245 },
    .{ .index = 21, .key = 1076293176 },
    .{ .index = 22, .key = 1076293105 },
    .{ .index = 23, .key = 1076303784 },
    .{ .index = 24, .key = 1076303414 },
    .{ .index = 25, .key = 1076303273 },
    .{ .index = 26, .key = 1076303489 },
    .{ .index = 27, .key = 1076304168 },
    .{ .index = 28, .key = 1076302933 },
    .{ .index = 29, .key = 1076305380 },
    .{ .index = 30, .key = 1076304591 },
    .{ .index = 31, .key = 1076304658 },
    .{ .index = 32, .key = 1076370089 },
    .{ .index = 33, .key = 1076370155 },
    .{ .index = 34, .key = 1076370760 },
    .{ .index = 35, .key = 1076305102 },
    .{ .index = 36, .key = 1076305235 },
    .{ .index = 37, .key = 1076329403 },
    .{ .index = 38, .key = 1076304526 },
    .{ .index = 39, .key = 1076304024 },
    .{ .index = 40, .key = 1076372616 },
    .{ .index = 41, .key = 1076371955 },
    .{ .index = 43, .key = 1076371459 },
    .{ .index = 44, .key = 1076292184 },
    .{ .index = 45, .key = 1076292430 },
    .{ .index = 46, .key = 1076292670 },
    .{ .index = 47, .key = 1076292972 },
    .{ .index = 48, .key = 1076303344 },
    .{ .index = 49, .key = 1076304386 },
    .{ .index = 50, .key = 1076304456 },
    .{ .index = 51, .key = 1076291876 },
    .{ .index = 52, .key = 1076291939 },
    .{ .index = 53, .key = 1076292001 },
};
