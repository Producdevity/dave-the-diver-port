const std = @import("std");
const jump = @import("jump");
extern fn run_jump_tests() c_int;
pub fn main() !void {
    try std.testing.expect(jump.lookup("setjmp") != null);
    const result = run_jump_tests();
    std.debug.print("Owned jump-buffer tests result={d}\n", .{result});
    if (result != 0) return error.JumpTestsFailed;
}
