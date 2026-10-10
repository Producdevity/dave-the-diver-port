const std = @import("std");

const Cursor = struct {
    bytes: []const u8,
    position: usize = 0,
    fn take(self: *Cursor, count: usize) ![]const u8 {
        if (count > self.bytes.len - self.position) return error.TruncatedMetadata;
        defer self.position += count;
        return self.bytes[self.position..][0..count];
    }
    fn integer(self: *Cursor, comptime T: type) !T {
        return std.mem.readInt(T, (try self.take(@sizeOf(T)))[0..@sizeOf(T)], .little);
    }
    fn string(self: *Cursor) ![]const u8 {
        const size = std.mem.indexOfScalar(u8, self.bytes[self.position..], 0) orelse return error.TruncatedMetadata;
        return self.take(size + 1);
    }
    fn align4(self: *Cursor) !void {
        _ = try self.take(std.mem.alignForward(usize, self.position, 4) - self.position);
    }
};

fn copyCount(input: *Cursor, output: anytype, maximum: u32) !u32 {
    const count = try input.integer(u32);
    if (count > maximum) return error.InvalidCount;
    try output.writeInt(u32, count, .little);
    return count;
}

fn stripType(input: *Cursor, output: anytype, reference: bool, enabled: bool) !void {
    const start = input.position;
    const class = try input.integer(i32);
    _ = try input.integer(u8);
    const script = try input.integer(i16);
    _ = try input.take(if ((reference and script >= 0) or class == 114) 32 else 16);
    try output.writeAll(input.bytes[start..input.position]);
    if (!enabled) return;
    const nodes = try input.integer(u32);
    const strings = try input.integer(u32);
    if (nodes > 100000 or strings > 4 * 1024 * 1024) return error.InvalidTypeTree;
    _ = try input.take(try std.math.mul(usize, nodes, 32));
    _ = try input.take(strings);
    if (reference) {
        for (0..3) |_| _ = try input.string();
    } else {
        const dependencies = try input.integer(u32);
        _ = try input.take(try std.math.mul(usize, dependencies, 4));
    }
}

// Keep the data offset fixed so streamed objects and resources do not move.
pub fn strip(allocator: std.mem.Allocator, bytes: []const u8) ![]u8 {
    return rewrite(allocator, bytes, null);
}

pub const Replacement = struct { index: u32, offset: u64, size: u32, type_index: ?u32 = null };
pub const Addition = struct { id: i64, offset: u64, size: u32, type_index: u32 };
pub const AddedType = struct { class: i32, stripped: bool = false, hash: [16]u8 };
pub const Selection = struct {
    keep: []const bool,
    replacements: []const Replacement = &.{},
    added_objects: []const Addition = &.{},
    added_types: []const AddedType = &.{},
    added_external: ?[]const u8 = null,
    file_size: ?u64 = null,
};

pub fn select(allocator: std.mem.Allocator, bytes: []const u8, selection: Selection) ![]u8 {
    return rewrite(allocator, bytes, selection);
}

fn rewrite(allocator: std.mem.Allocator, bytes: []const u8, selection: ?Selection) ![]u8 {
    if (bytes.len < 48 or std.mem.readInt(u32, bytes[8..12], .big) != 22 or bytes[16] != 0)
        return error.UnsupportedSerializedFile;
    const metadata_size = std.mem.readInt(u32, bytes[20..24], .big);
    const data_offset = std.mem.readInt(u64, bytes[32..40], .big);
    if (metadata_size > 4 * 1024 * 1024 or metadata_size + 48 > bytes.len or data_offset < metadata_size + 48)
        return error.InvalidMetadataSize;
    var input = Cursor{ .bytes = bytes[48..][0..metadata_size] };
    if (!std.mem.eql(u8, try input.string(), "6000.0.78f1\x00") or try input.integer(i32) != 13)
        return error.UnsupportedSerializedFile;
    const enabled = try input.integer(u8);
    if (enabled > 1) return error.UnsupportedSerializedFile;
    const added_count = if (selection) |edit| edit.added_objects.len else 0;
    const added_type_count = if (selection) |edit| edit.added_types.len else 0;
    const padding: usize = if (added_count != 0 or added_type_count != 0) 3 else 0;
    if (added_count > 100000 or added_type_count > 1024 or
        metadata_size > 4 * 1024 * 1024 - added_count * 24 - added_type_count * 23 - padding)
        return error.InvalidSelection;
    const result = try allocator.alloc(u8, metadata_size + 48 + added_count * 24 + added_type_count * 23 + padding);
    errdefer allocator.free(result);
    @memset(result, 0);
    @memcpy(result[0..48], bytes[0..48]);
    const file_size = if (selection) |edit| edit.file_size orelse std.mem.readInt(u64, bytes[24..32], .big) else std.mem.readInt(u64, bytes[24..32], .big);
    if (file_size < data_offset or file_size > 16 * 1024 * 1024 * 1024) return error.InvalidSelection;
    std.mem.writeInt(u64, result[24..32], file_size, .big);
    var stream = std.io.fixedBufferStream(result[48..]);
    const output = stream.writer();
    try output.writeAll(input.bytes[0 .. input.position - 1]);
    try output.writeByte(0);
    const original_type_count = try input.integer(u32);
    if (original_type_count > 100000 - added_type_count) return error.InvalidCount;
    const type_count: u32 = original_type_count + @as(u32, @intCast(added_type_count));
    try output.writeInt(u32, type_count, .little);
    for (0..original_type_count) |_| try stripType(&input, output, false, enabled != 0);
    if (selection) |edit| for (edit.added_types) |entry| {
        if (entry.class <= 0 or entry.class == 114) return error.InvalidSelection;
        try output.writeInt(i32, entry.class, .little);
        try output.writeByte(@intFromBool(entry.stripped));
        try output.writeInt(i16, -1, .little);
        try output.writeAll(&entry.hash);
    };
    const objects = try input.integer(u32);
    if (objects > 1000000) return error.InvalidCount;
    const table_start = std.mem.alignForward(usize, input.position, 4);
    if (objects != 0 and (table_start > input.bytes.len or objects > (input.bytes.len - table_start) / 24))
        return error.TruncatedMetadata;
    var retained = objects;
    var replacements: ?[]u32 = null;
    defer if (replacements) |indices| allocator.free(indices);
    if (selection) |edit| {
        if (edit.keep.len != objects or edit.replacements.len > objects or added_count > 1000000 - objects)
            return error.InvalidSelection;
        const indices = try allocator.alloc(u32, objects);
        replacements = indices;
        @memset(indices, std.math.maxInt(u32));
        retained = 0;
        for (edit.keep) |keep| retained += @intFromBool(keep);
        for (edit.replacements, 0..) |replacement, index| {
            if (replacement.index >= objects or !edit.keep[replacement.index] or replacement.size == 0 or
                replacement.offset > file_size - data_offset or replacement.size > file_size - data_offset - replacement.offset)
                return error.InvalidSelection;
            if (indices[replacement.index] != std.math.maxInt(u32)) return error.InvalidSelection;
            if (replacement.type_index) |type_index| if (type_index >= type_count) return error.InvalidSelection;
            indices[replacement.index] = @intCast(index);
        }
        if (edit.added_external) |path|
            if (path.len == 0 or path.len > 255 or std.mem.indexOfScalar(u8, path, 0) != null) return error.InvalidSelection;
    }
    try output.writeInt(u32, retained + @as(u32, @intCast(added_count)), .little);
    if (retained + added_count > 0)
        try output.writeByteNTimes(0, std.mem.alignForward(usize, stream.pos, 4) - stream.pos);
    var last_id: ?i64 = null;
    if (objects > 0) {
        try input.align4();
        for (0..objects) |index| {
            var record: [24]u8 = undefined;
            @memcpy(&record, try input.take(24));
            last_id = std.mem.readInt(i64, record[0..8], .little);
            if (selection) |edit| {
                if (!edit.keep[index]) continue;
                const replacement_index = replacements.?[index];
                if (replacement_index != std.math.maxInt(u32)) {
                    const replacement = edit.replacements[replacement_index];
                    std.mem.writeInt(u64, record[8..16], replacement.offset, .little);
                    std.mem.writeInt(u32, record[16..20], replacement.size, .little);
                    if (replacement.type_index) |type_index| std.mem.writeInt(u32, record[20..24], type_index, .little);
                }
            }
            try output.writeAll(&record);
        }
    }
    if (selection) |edit| for (edit.added_objects) |object| {
        if (object.type_index >= type_count or object.size == 0 or
            object.offset > file_size - data_offset or object.size > file_size - data_offset - object.offset or
            (last_id != null and object.id <= last_id.?)) return error.InvalidSelection;
        try output.writeInt(i64, object.id, .little);
        try output.writeInt(u64, object.offset, .little);
        try output.writeInt(u32, object.size, .little);
        try output.writeInt(u32, object.type_index, .little);
        last_id = object.id;
    };
    const scripts = try copyCount(&input, output, 100000);
    for (0..scripts) |_| {
        try output.writeAll(try input.take(4));
        try input.align4();
        try output.writeByteNTimes(0, std.mem.alignForward(usize, stream.pos, 4) - stream.pos);
        try output.writeAll(try input.take(8));
    }
    const externals = try input.integer(u32);
    if (externals > 100000) return error.InvalidCount;
    const added = if (selection) |edit| edit.added_external != null else false;
    try output.writeInt(u32, externals + @intFromBool(added), .little);
    for (0..externals) |_| {
        try output.writeAll(try input.string());
        try output.writeAll(try input.take(20));
        try output.writeAll(try input.string());
    }
    if (selection) |edit| if (edit.added_external) |path| {
        try output.writeByte(0);
        try output.writeByteNTimes(0, 20);
        try output.writeAll(path);
        try output.writeByte(0);
    };
    const references = try copyCount(&input, output, 100000);
    for (0..references) |_| try stripType(&input, output, true, enabled != 0);
    try output.writeAll(try input.string());
    if (input.position != input.bytes.len) return error.TrailingMetadata;
    std.mem.writeInt(u32, result[20..24], @intCast(stream.pos), .big);
    return result;
}

pub const bundles = [_]struct { name: []const u8, hash: []const u8 }{
    .{ .name = "02ce0b3c387a1666d5103dcdcdb70e04.bundle", .hash = "6adfa71f8bcb5b451221c87d31337db26b7d34a50415a4a51b3d2a8f87e324ed" },
    .{ .name = "02f8fd78a9865b4516165add9fbc9d02.bundle", .hash = "47efdf61ed50b1d574526f3e97c64231152b1afe38b72a732850ad01722dcf8f" },
    .{ .name = "02fa35f540bf5b653b1aca9d08ebd418.bundle", .hash = "b00d278ed2c4201eb8f5dbd193c26a38b2238722e48406cbb6395932cbdaa196" },
    .{ .name = "04acd6df960145df440e1b5e2c054b2c.bundle", .hash = "3f4c7af41830ec2aa2552e550b578c41b51e297243e016073ba8502046620f5e" },
    .{ .name = "04eb4c5d74155b0217b4f49b62ec7a24.bundle", .hash = "ccab4c827084b539133b999fb5f4376a23d42fc67559425c300bdcc2977eca68" },
    .{ .name = "05850348195c2bfc5b8268851934add5.bundle", .hash = "2025198b29098fcde7106a910b5eff27db15ae8974dd23e071990a11f22a0bfe" },
    .{ .name = "07e772bbaa096d6ced586ff63ecff2f9.bundle", .hash = "3ba42dcd462dff14b9baa30a341810e31e836ef7dd96783390e3e6ceae07c338" },
    .{ .name = "08e37aa86b3d6b2f3af54eff64f19d01.bundle", .hash = "f2ff3a356c8a58cf8a4ebccf597788e65ef58f1bab5dbbe72fc97ae26a881266" },
    .{ .name = "09de9a997aeaabab92a35d29070006bc.bundle", .hash = "e6072c9516f6414e8bf6d60f896c1c63f083fc303e23f1b5f6dca77b0b6b3848" },
    .{ .name = "0a5d9379987d0a88702c6d270878ef1a.bundle", .hash = "56669eb770f11b0a88ec5a04a39a8f92f5fb0c028dbc61233b2b3213273655ab" },
    .{ .name = "0a89d2ab138f3e87a0fe7fe65ec99b36.bundle", .hash = "5ac60e2ba57745ab5a41d8c64b56fd4061dcc0f50581723921865c6713b174fd" },
    .{ .name = "0ac9b6006ed7e5d880dfb7330ac8c98e.bundle", .hash = "b485e541a248cd900cbd723bb382251112157d7c8a17787f4876f5d04f9bde84" },
    .{ .name = "0b0846ae80dc18e59d7f978e44fd75fe.bundle", .hash = "44d2687bce0b4f040dbd72f8b2d10fa209571b624f0eb4b56ff2ddf364dfb20f" },
    .{ .name = "0dcde0b9cc8e49feee461524ded15b1c.bundle", .hash = "0689242ee2c15489eb04066dc444519a6069ebe04fad99d8e62e49dfed9d66de" },
    .{ .name = "0e3c1d05e88e8033ae0d02ca4ed7e5f8.bundle", .hash = "213e50df7b421494309de63a44edc534ac7e010881e040e90993020e0c7676b3" },
    .{ .name = "0f09522ebe6182619344c993fa93ad5a.bundle", .hash = "ea11b2a2dcb4a58044e26633c68195ec2975ad617cae5b037a44a06720b2f8dd" },
    .{ .name = "0f4c6b72eba4097fd8a5a030e94905a6.bundle", .hash = "aafc1b39164ede1bdac5fe1b728fcb677eddc86acb68708145d31bbb2bc4320d" },
    .{ .name = "0f609c38ef71021ccbbd602456c115e8.bundle", .hash = "e59b2da8ebf2cae84e765cf54646321e13195179dabe53f246bcd7c3765cb5d1" },
    .{ .name = "1351f69b2201c8a717823a9ec81a38c3.bundle", .hash = "46ebbefb713a7f1954bbadf18ee70e83d54f701ca681201d081388d6600d7244" },
    .{ .name = "16529c3f11156aab834787ea69c09abb.bundle", .hash = "26e5d863a2f33fbda173e594c6db4f3459ba0566975cc801901324a4869f44c4" },
    .{ .name = "16bdd6de4e84173a5ec2bf8104b348c8.bundle", .hash = "add75896e1aba2a4a847629d9aa1bcee0c8c51c6a1504640e8e217c4e50cf935" },
    .{ .name = "18029d1ad932928d7c5617bbb5969874.bundle", .hash = "1bb0543cd1df6a4c373d132964c527f919f3b258bcd015f9f46a5f966dbd8f17" },
    .{ .name = "1bbf0837d99369d8eff7d924f05d5137.bundle", .hash = "4eb3bbd5ca73669f84e5101f8ed5c7687d2130eba9f586bd5d7316d2f64c246c" },
    .{ .name = "1c8e6e86131d728ecc8eb1bef5bde3a7.bundle", .hash = "be586ace464760d9a27ed251f3e1144a54b6d9bac2839d6569eca6349fa5f3c0" },
    .{ .name = "1d5aef8359901d12fc06877870c72d5f.bundle", .hash = "e5a01a75a05b82511a8547eaede939e4c5acd91d5b7a37679eeede08e089583c" },
    .{ .name = "1e75ed575692a8bde25bd8af6f194f2a.bundle", .hash = "3db053ea34c3ac9d1e18c61a71adc03c315fb672843844f8359e0c40e18c759f" },
    .{ .name = "1ea3058e27ff07d152863f31fa362833.bundle", .hash = "8f3bde8a407ca46272bef182c52e1cc118ace88ba5407b82a9b149b3e6796a37" },
    .{ .name = "1ebb3147e815bb0cb5c2331fb05f9fc9.bundle", .hash = "0382170daf46ceeb0296963886efba88a454fca256baa83c62eeab440acf30b8" },
    .{ .name = "1ff124f4af139107c614edb592db3805.bundle", .hash = "fc6c77e9968c0739c4ffa3d62be680fa20162825090d34ec1659ab2bacf8bc41" },
    .{ .name = "20fb10ffd103df485a76b3229c2a9074.bundle", .hash = "4a698bf6c12c5ea67f72cb77786ea3370c0dd40bab16a186a92721acdb90678c" },
    .{ .name = "219014daa54e4c079588358c2ffba980.bundle", .hash = "c62fa2e9d40f1073ef7c9cd12736167dad9a472f16ae97b5adef62f509932d3e" },
    .{ .name = "219b817af4a6efaf3ff3c88d7b0a70de.bundle", .hash = "2b02ff59178aaab89d9e698bc96e9661b909f43c8dffd9de73898f8e29f4845c" },
    .{ .name = "2299e2624573170ec49c2fc60e1dd87e.bundle", .hash = "dfb2a9d1efb5a3a6e7e39cfbbda350435019b48685c3d1b5fd873f3c40196001" },
    .{ .name = "23776484126a50933d49279facd14523.bundle", .hash = "805581f7c99267dc04c75d2998ad882dd04d670e7c915897ba1c919cbd7f3659" },
    .{ .name = "24446f9fcdd6efe136cde5bb209ff096.bundle", .hash = "dde841fcb5a9d3af413836905e4f1373d58b18fb7774e0b7b9514ae85774f19f" },
    .{ .name = "248d033daefc2d1b267e457832bd8aff.bundle", .hash = "b997353ad5bf6bd9de4bd4070b5e58a678117b611b8c009a31b583a28218447a" },
    .{ .name = "25d769eb487bc560383305a6e1f0e3e9.bundle", .hash = "7bdb53db6b78af7b61340bfface1ec8f6769e70a0be84b2490742c0c181071bc" },
    .{ .name = "2600f972283d0ac0aedf470f75e9c42d.bundle", .hash = "6a60dbecef97ededa223faf46106758a5eba8b17617a1b6e8c4fac5a9aea3fa2" },
    .{ .name = "2817df555102c31ae80b38a66b25608c.bundle", .hash = "ddde77ad19d6dadc6bcb52c16292e7b74d1aa04ae938f56802f296079a4ab991" },
    .{ .name = "289af80ca492027a13e12090206a1679.bundle", .hash = "af7636559d2d1d5113c2f149da306715c5f2acc8bfcc19b5bbbf855462981cf0" },
    .{ .name = "28b75fd05134ab465032ced340fee8c0.bundle", .hash = "ab47382e539989ca9c02c37ebcd8113f4f086c5231678258b85f55e9b2bf148d" },
    .{ .name = "2934249a9801988ec1391f39031b5602.bundle", .hash = "d7bc692e0067c5a9d17b6c57c6cd67d5fc532291523931b54a5b34e57202826f" },
    .{ .name = "298de510b263081eae82e9e2ac335543.bundle", .hash = "7b555c928696fcf28621ee4dde4304ff8845e65b44716fa36f19ef77d0339f1c" },
    .{ .name = "2ab58c822068a5ff53c7c5b8b13dfd51.bundle", .hash = "9f2a67ef5f63d159053600f534f3f6ac012a9afd1c378d07a9e4798e6824db27" },
    .{ .name = "2ecc52b9b9f85ac6c570c2c18370e52c.bundle", .hash = "0cbf0d90019c1b4025eba10ef4d94705dcb3e695ba223235ce7c98ed8f03451e" },
    .{ .name = "2fc30e52320ef22ece525a95a32bc21d.bundle", .hash = "328b7a8736150db1bde0d428d897a79094e24c82fb553055e999bf14ef65c91a" },
    .{ .name = "305d7139976c6d436f8bfdd7040ad626.bundle", .hash = "57a4ff4458260fde482ff485dbb3fefc6ddbb146661489ef719b6200591ef9c6" },
    .{ .name = "30cb9530bd3c83f3fdf7ac41c04213eb.bundle", .hash = "2219ffa9ae8698961d08d5d49a14a3b896f14adad8cc059e53340369f362e8d6" },
    .{ .name = "337550e6a9376b943d89593556e21451.bundle", .hash = "77fe536e538783fa7b1bb0d8710fa10b57f481a4f592c8d6478a547acf52f597" },
    .{ .name = "34e30cea5651e3de03d3dd25086ddc99.bundle", .hash = "8ecbe866511393e482871c8748104e128f7f8bac1c20973339451e3f5710ffd9" },
    .{ .name = "352d4549f4a10d99eac4e4d41239170d.bundle", .hash = "19d955d5b5fc45c76bb3f64824eb80bc0f832af21a885566855785e3b029c502" },
    .{ .name = "3559d1527a94c9310ee8477b4e4cc1fd.bundle", .hash = "c57427d8178047349c1a6d95003b6bbf888068246739f8ecfcbafcca5666bdea" },
    .{ .name = "3626f40afbcb39fc53adb229fa30145e.bundle", .hash = "ad351c9b643818282cc1780a4596931931a0c865a1aae1d7d35e2d1d58d45e8f" },
    .{ .name = "3663988ba0cc829fd100e15be90e8b83.bundle", .hash = "353a0eff6066ede595ade3b66d60c9bd13755625596d96524d605545b885d514" },
    .{ .name = "37b8900a59246128a8ea77655c90229e.bundle", .hash = "5b91342adfa6a5f2174bed4437bf5f6f0e656e8b385ec0f6dc628ce6a7baa303" },
    .{ .name = "3824a61449d2b836c46b21637c4f8c27.bundle", .hash = "adf85811454caa0923ba8dfd42cb8ca584e799606a109b53bb564cf4ac09e212" },
    .{ .name = "3a60098fb13c8c7d398be1d704af07fe.bundle", .hash = "ef9ff19d8f952d82c0d6062fe4dec59870c3e61b0d98162885569a96a36fa186" },
    .{ .name = "3ad587bd57e35feb665bcbe839df0312.bundle", .hash = "897e8d8a0035e13fe128a42ee336d36e20635c8107b3eb54b411fa49438c6243" },
    .{ .name = "3c5886315505b54192b7e4e45893f10f.bundle", .hash = "a36dfe6c80128d46d72e78ff2072e8c5fbbd72a05241dd6c8a999c09da7a5a9a" },
    .{ .name = "40410c5daaeeccd6367b8b32b3354f1c.bundle", .hash = "284cca8ac3c771354c6239b96167dd0113d158da489bd41de4f21cca8a10e2d6" },
    .{ .name = "430488c9426def7fd5c8e618ed1ad7bb.bundle", .hash = "6d8daefe472aee5be5a066a08417db49cd76a8a88196ff48aea476189b2b9b7b" },
    .{ .name = "441b0b7b863237df72273931a2a8b9ab.bundle", .hash = "6e9d18e9db9814c8a73150dcea6e51a318f53ff44e86556f0e623ae95a1a3a1b" },
    .{ .name = "465623912a74ccfa79046f703638d3b3.bundle", .hash = "a6ac7677c2413285a63c9d6102d7f5fe6cb95682efb0d4c269b3c3cd7997d0d9" },
    .{ .name = "474f65a0366991bcf4d223485e90176b.bundle", .hash = "fedd22d562590f7d2bef89439b985a62908344ed406bbc00f64676880e0fa55b" },
    .{ .name = "4824d4f8ae008400e33bafe3ce2bbe4e.bundle", .hash = "a1406f92a0b440bccce7482b8bfa22e29cfd5a22cdc43317c892e9fffb7a7fff" },
    .{ .name = "48c38120e41ac53aaa3a3177dcee8032.bundle", .hash = "0883674d2a6cac185f1d5cc2561f8801f33583cdb5f368e5c2667c8b3c6094ac" },
    .{ .name = "4a74e9b93fa318578273ef86280ed571.bundle", .hash = "be9b38592b9cc5a2e2e1eab07152a95314fad2fca191689302978c7acbf0cf28" },
    .{ .name = "4ae0281a519948d879a0e08c49d9cb91.bundle", .hash = "aa799b158caafe924418f042503df92fcba4e7abd38e3738cbbd3557dd5ec8c7" },
    .{ .name = "4ced6aace2bf1388b17babe60e3eaece.bundle", .hash = "626758edd713efd1703d86e632472b7cb7e73087e666645145e7c8b49469866a" },
    .{ .name = "4ed89e9ae9f0d12de41420139018c83f.bundle", .hash = "11710e954a2403d67024d19681d27773f07cbed5a32d67a7a46d3885fd072b65" },
    .{ .name = "5074ba57221775405994eb880c8d6a4e.bundle", .hash = "f3cbed4226689a548a0471cdf3f6d5738f793ed5aa2032d9aaddcebcc3aaee05" },
    .{ .name = "511512e8da9048f42d52016836dc8bb2.bundle", .hash = "784e9008acd0825ed1f6ecda325343d1eb98cf2f25d9d71841452156e943196e" },
    .{ .name = "511c213f47f82f5a91946c040ba9667a.bundle", .hash = "c25869ffbb9d2a57c60a93adbc3c535cbdb146f60fce4579a7ef398ff4fb2d32" },
    .{ .name = "519d7713e5d65b3642f952f6c7c3ce41.bundle", .hash = "84f443c0b851c7e6502328c2a4eb8dc3800f061e115f3d64ea2057b81a5aacf6" },
    .{ .name = "54f55d2587716f8608c8c8758e8e56ee.bundle", .hash = "7325d16e1651c8ad10615b31ecfc1800171be71eb94cd3dc14ddae5cd0e8dafe" },
    .{ .name = "5ae826a021043ec96a7b860cf316391b.bundle", .hash = "f30edbfa09286e7b1631d3e8758523a2c3ae3aecf346e4da749f65e58a019eb0" },
    .{ .name = "5c9597be714c917202a7bd3a6ca3c05e.bundle", .hash = "c331d488d687434cb23fada5a61c4e459d414fcacc9c8eb573d3f68a43faef88" },
    .{ .name = "5ec410ccfa8728d430ccbf09dda7d153.bundle", .hash = "fcbeb105534f2cb80b1fa6b8c75a10ab025b7b8680b8da7154da5e9b92a8e16f" },
    .{ .name = "5f3d563f9c9f2e0c40998a1062cd7589.bundle", .hash = "d829b3a9a9fe09a1ed9af7ed2f1fa59de18f29a06a1240d3a8a7e7e81a082007" },
    .{ .name = "5f60554eb5aead6da72a90176cbfa7b4.bundle", .hash = "ffb7e79fcc0a8e2df61eae2557f96d07fe57a37e958560f0f8a2a81309e72d6a" },
    .{ .name = "5fb8491b46e8d61f8b95c5e76f837694.bundle", .hash = "8092d126a38a09e9f8b58a221b7cbc3b0292c3cf490f13b80042a61f56797144" },
    .{ .name = "60f9292c72cb390d1a8c932fe9ddf240.bundle", .hash = "32cc50d33f243e2c3c5c92450207821a1e505821ef3216480f9a427d5b61fe48" },
    .{ .name = "61440e112066824ad080d8dc71898a29.bundle", .hash = "23792f6a8789f7e5191b56710254b16c173555e0c980664e59020477fb04ea8c" },
    .{ .name = "6144a9d5ac89dcc638482a2b91117c00.bundle", .hash = "dcca92630e38b73e552f123e9a4b6dee319d1a02261be26fc8f9106ba19e52a6" },
    .{ .name = "61614a01dd443a888c8b6f1590b2cb98.bundle", .hash = "0e272a42512c6d5e259845e0d6b75bd2ddcf16bd9fc8c5e7dd221d4b2ebb47e3" },
    .{ .name = "62011971d0888f8b6395409db31f640a.bundle", .hash = "7f3882392e50816fe09c0853efbd7094d5a6af466ccfb27906839f0679cb9a5f" },
    .{ .name = "63065041f866f0c1cf7d0765feb380fb.bundle", .hash = "9b7fd006cb6525aaba30f847ed9d08c2bd1d7e971ec7b03d2789dd7607dc3ef5" },
    .{ .name = "63261426ff93c94b0a54ea1c3f451c6a.bundle", .hash = "941ce6ce007aa949613b61232a642206bb8a4921e0410fec95349f766ce8a8c2" },
    .{ .name = "63aaa4ce65c2e9c5cb195a6b3e1c47ed.bundle", .hash = "031fa533b49215393e5b765cf66f6a4e79d8b221469152c04d90350af24c849a" },
    .{ .name = "64330590e2e9aba0dfae47c46e63b090.bundle", .hash = "a8035274f7914ed7373b44745ff9e6ced011c633cd37ac43f58085d76b3d9e67" },
    .{ .name = "66773f2e88abb1cceaa3f6bcb86769a1.bundle", .hash = "acc2e6c5a5751658092533666925b3bd7a7406625f290f0682d3ae9e1db4654f" },
    .{ .name = "67f700ef231ecf7bed156852ecb5c9d6.bundle", .hash = "355350cd5ff9337795ac84b4f22a8e72a6a7dcb85d97312f0fdd4bc27663545e" },
    .{ .name = "6a95a1019672b4bffacccad7972f02b4.bundle", .hash = "2427c99a86a62b3887f1d68044cf9364fc31457e80baae47f62e3bb76d41732a" },
    .{ .name = "6eb4d95ab2d9c84ff28cf7204b45a926.bundle", .hash = "3e4e09e1b9ff6ef62f7129373dc68c7974e31090668b4d375c02f7606f84bf49" },
    .{ .name = "7017bf0646aaeb447f959197760c8a73.bundle", .hash = "cd552496f4a2cdf92841be39c040fa1e0c1093e367bb67bd05ce4022944d651b" },
    .{ .name = "70366c392cc0e99f8c49a9ebda8a665f.bundle", .hash = "ca7860891cb9a755159f5f71710997f668438983c24de52be78c0d6c691b9cd2" },
    .{ .name = "707d3dad7b9f84f6eb5de4006cbda031.bundle", .hash = "f53d8f767544dbc2a06d8b33e26c479bb27d7dac03d2a81995af0bad4055a4ba" },
    .{ .name = "70c869842cc7acd8eaf41c81843912ee.bundle", .hash = "d2e92e4e8867d502b99d6f4153f197fb4ca424e75700428279fb049432e90e34" },
    .{ .name = "72e339b6c936768dc21f45333404a9c9.bundle", .hash = "fbd6e1578808c5e7effe30203947a526afd0c440d22ac01e0e77c9463adf0c44" },
    .{ .name = "76ee9b22363ecdb6ed40f0cd891c1c2e.bundle", .hash = "2296c6e79adfca48d0176c455548f34dd32006cb2ffde2bc1f4015e86c3f7d61" },
    .{ .name = "77c47db41357c177996da6baca0f00e5.bundle", .hash = "25a70303f43079366f006e76958d0af1f66436e693264ae8ea786eb782aa3798" },
    .{ .name = "78531b4f61ebf5a60152ca26eedc359e.bundle", .hash = "778aeb689ade67dd7f768a7a96b2d2e9cdfd6c958f274574ab330b1f48f18cbe" },
    .{ .name = "785486cef2d7af37c977cb1a26a3f412.bundle", .hash = "b521940991ac3870c888b2ba1780135509501229f562796fd2ada5fe4b23d5b3" },
    .{ .name = "7a46bca6471b490831d11c0c15078745.bundle", .hash = "e9c7a000eb994b3f5e5fabcef0f736a1241ae7bd0f2d82c2ccde8bda5b4def9f" },
    .{ .name = "7ec714e31455e15062d5da1ca7192991.bundle", .hash = "dd4d13718c235561bcad73dd837a753e70b2546b47b39d8b59326e62c9b3a07b" },
    .{ .name = "7f13ed4789a26f0b33d2fb33466532a5.bundle", .hash = "aec6ee8624e81371a28adb463a16ba7e2294c29034257a5fb9befb2462d6adb8" },
    .{ .name = "7f643c5dab7be1f8a3b9241be967f818.bundle", .hash = "c0975d131c280ee05f777faf5958ded11ad20dd6872492ec42f68775fa29938f" },
    .{ .name = "81749fa4aabe5e3a769684350f38e68d.bundle", .hash = "1e13e3a590b5878d8a5b61e0018c3223b42b405db49f6d02500db99b6d017d4f" },
    .{ .name = "81b474c24aa56f6af47363ecc423f945.bundle", .hash = "1861fc1283d7d703686c63f4e090a9571c93ade360738e37f3815c4a3483c9ef" },
    .{ .name = "81b4dda1fc5ce6fc0401d090094792bf.bundle", .hash = "cab420182f8614ec57f498324049fd12ec193ee45072f9e1c25ed89fdcb57729" },
    .{ .name = "8230cd9c2d30dded3897ac6ff5c7f198.bundle", .hash = "62b6d8aa81ca20c99fc39ba7e4b7ee820a867ee7ddccb6ad81020f8de20d895b" },
    .{ .name = "82cf4df966e71e7228858d6066cf07d9.bundle", .hash = "9ff056d6e6734aae667e18d8cd2bbbcf4c73b7e4c098ba94fbd3f9adf34b0ccc" },
    .{ .name = "8428945955e10561aeae71a41957e89c.bundle", .hash = "0021ebf8653473d53534f378e236e498f912c4c07f6636080b083293fc65f428" },
    .{ .name = "8440997f79fc7c77fccef45e4723f737.bundle", .hash = "5efbf17dff087cbd22148629661f6e7c74a81efd23676c9cd31f51f078e913cb" },
    .{ .name = "85d5c86f68c9034c2ddd026bd939af87.bundle", .hash = "4588521baeb2c303afb426f32fe56ac054c0ab281b3d47060b2f736658a9e148" },
    .{ .name = "87141759f6dc11308bd45cf6294a300a.bundle", .hash = "4c48f79b92892b5b8c09876e30b645598b2b70572ec1f6b45ab76def487c8517" },
    .{ .name = "87395816a7a7f27fcf09d42a324f1633.bundle", .hash = "11db715d72acd0e3ac4ac31858517ec474fa5d1299c3ee561736b8083944f50f" },
    .{ .name = "8796df5fde97578301491e4619a8eb47.bundle", .hash = "bb6209e664fe93c5bc05116c254a0c5689cd4f2e9a9017c423addb631c9fdd4b" },
    .{ .name = "87e4121b819c27442fb9ce49af2a7d0b.bundle", .hash = "acb98af8de1c9cf6722eeb93f13328cd87a07b584a1a37152654fc1f872d4af2" },
    .{ .name = "883ab8a2b3517aea5117871127183454.bundle", .hash = "15bb0ef5baff4f1b5d3f6de56f75437098f6467cfb479acd60268d6d3b43cc3a" },
    .{ .name = "8884b5d4d0b48429150151e0f7003adb.bundle", .hash = "02ee26202b9f0bd260ad765e55e0d4f486f22f98a5b7224edb1990f0f0f20849" },
    .{ .name = "889d1b0c29bf2e5799219fb551e861f9.bundle", .hash = "b5703354edd5cdc711dbccc56b6ba52e92906abe130691decb048297a7dafe30" },
    .{ .name = "8aad0723941886a22af7e61fee369e83.bundle", .hash = "914380e1367b6b45ae726b65203ec11a3d59b5b2e217de5d17009a5a0f49b431" },
    .{ .name = "8d2860a807d9b9f39a0655342d589090.bundle", .hash = "205ee949dedfe0da4b4e1f5ce3939e68e6fc01ab79118743b4e560474782d345" },
    .{ .name = "8d64068223ef2c04b7fe2452af321927.bundle", .hash = "85bf1569ad71f282c3eb223d52aa5c62cf296f69f850cba84bdebfa2ec391605" },
    .{ .name = "8fdc5fcfcab378abfb54694f22535f0b.bundle", .hash = "02d80f8d91056dc286b95e359d6ba9c113227b8caac8d3f784af5e62d1e0f875" },
    .{ .name = "913fab7a0db02b746c6c5909bd621908.bundle", .hash = "713e8f88a51ba3344c8e099661f31f4762e588e04a79f915747d2f527e5d4f04" },
    .{ .name = "91d0ff54715474b9bbc8ffb4819ece33.bundle", .hash = "8481f6029a1d66cf083bec48fb5ed7127a1948d655d2c9ab0e8d9fe14f24c759" },
    .{ .name = "922b7639d308edd54bfcc03dde899898.bundle", .hash = "fafbb10e3d0120fd19ca83055e6dd34e5af2a1f287691a7ec44a771b82711d64" },
    .{ .name = "931368953cf7ce3bbc56547fc45c8e85.bundle", .hash = "0bd6c73a0afa2d71111b367f488590cc39221a7f50a6cbc9bf5c675c25d94279" },
    .{ .name = "93773f9cc0db2b351569ba001130ac9c.bundle", .hash = "1f9d4469d7427b779fc2c9cfadc2d2e29c0651f3c427d4395049a7c41e529162" },
    .{ .name = "955f9b896da64d9ca09de3f6c185a4b7.bundle", .hash = "eb544998653b6d68c8950be2bf4d91d392ccf32052111fa44ad9e6e4f91bd3ab" },
    .{ .name = "98656cbf96e02cb02e86c411f5c1ff3c.bundle", .hash = "89c61123f8ec68c7047030d31f4a5576d26fd9f6ce1f73fdc06ea98c691f4918" },
    .{ .name = "9a3d7ab9324b105acc410fd5c2427727.bundle", .hash = "c4e08e538e8a463ecc7c8058d088a0abc82ef39af2d709ac7884ff12b3b1a874" },
    .{ .name = "9d87785abd7cf6bf8d4566bd3c987721.bundle", .hash = "feb92dc308ce798ecd931f22ddfd8258785e019d32c0faf8ecd717b8ac6bb815" },
    .{ .name = "9df6c1c50a9521c3b39a0ba44deade0d.bundle", .hash = "66ca6687754078b0d5e539b62489d20e82a31b54cb830064a41d34b640b24878" },
    .{ .name = "9f909b048d07716b9a7bb9cc981f55a5.bundle", .hash = "2a3fca426416907e85fa82eec26e4a7cf9395d9e993e4bce36403e65e5211f31" },
    .{ .name = "9fa37f77521f4210be2027f745e44623.bundle", .hash = "194d29e4f6499190ef70bf55f2f4a11058f8816205edd6838d80916b0c61a376" },
    .{ .name = "a00f7f1a9db40accc932b20be7eca272.bundle", .hash = "b2a8711c9a830b1b4d461ad7e03f555c83fc5b31b1433a557399b2b32c556925" },
    .{ .name = "a1a4fe551023abac919a3f3e7ab959f6.bundle", .hash = "4dc621b4f83b90623568568e813151d6b07b98cd80fedebe50c4351a7379ce73" },
    .{ .name = "a4192ccdaa828e77e9c9983e1667dde6.bundle", .hash = "d5967214ff15480ffaea7196e6f74256dfa9e7a73ef24b02f1524e1303f27b6d" },
    .{ .name = "a422538ba5435ed9f78d2fb92259e080.bundle", .hash = "c942e7bbb87bca4ade51884de1b4a27673cf649bcab79621df417d76006660f1" },
    .{ .name = "a431f5d0ffcbb0b76ed6525c22dc3075.bundle", .hash = "5add54d592066b36a19bea34c50226dff6fd77624abaa373beb83c9ae8919397" },
    .{ .name = "a5e75b36b0afb17f425d8b3f639ee4d4.bundle", .hash = "d2151e7795c9a317644eb337fb8efd8cc1139af0543cec7e5b32cd62a86ff7d5" },
    .{ .name = "a764af4da3107fddf5725f76454af9e5.bundle", .hash = "f1e0d042e984cd86538afda406048e9ed5895c329eef183661448a39a4bfa4cf" },
    .{ .name = "a85d7f637c784298145af08d9df8c627.bundle", .hash = "1f55aa41961c7c6432718439225d25cb505fff7dbc3348bad2801e6173a83fea" },
    .{ .name = "aa3ce9823c5dbf286e580d4f9ac6f8f6.bundle", .hash = "80933b1c0c2c957c0ec10678f5e64775b36efd34f70dc25023a97a496ff45227" },
    .{ .name = "ad66849ae72d8b6e5e921b827d3dd69d.bundle", .hash = "f453c972c78487550f578134b7142b8873d6edab5143f2c7247357a2ed02b744" },
    .{ .name = "add12d384f852f20b99369f00dc5a9d3.bundle", .hash = "cdfe88631c68becbdf59db1133752ead06bed7fd6c3f9e8e2f58fa9b37857b01" },
    .{ .name = "af0068366e2cb04c413faaabc4016d93.bundle", .hash = "6d3343ae3937945ca59f5c8a89324564c0475eba63210dbf9a0423dddef57663" },
    .{ .name = "b003480c66703a914032a866c3dc8f69.bundle", .hash = "ecbdca517a099c4a832c982608ddea75bbf0b5a6554358989f3f508b30cbbe95" },
    .{ .name = "b1238476fc8c5a2e4a7b9b4ddb800282.bundle", .hash = "988e5982fc36004fe0cc3aa67132f4fed76325be25ac678db52dcc55cf2299f4" },
    .{ .name = "b30371271af883adbebfe75da5dc6748.bundle", .hash = "e5bef14432b684bbaa36fcd67f6d8f73b5cae9e94bb1932359b6ea443e024866" },
    .{ .name = "b346c1c874a0ee8e836f406a85d58e7e.bundle", .hash = "67c30dce3986cc6c41e1812cb292d1d6d6aed9a1268851f98b5567cd0f94993a" },
    .{ .name = "b397151b343484316c8717aae8fe86c3.bundle", .hash = "696989c9f520758c665ac4281c1e356a64ef067fda95a2cc924ec675b67a6e28" },
    .{ .name = "b6762dba525d3dc48f270af05019249d.bundle", .hash = "d7698be18b05693578c63ab2d12c5296e5426880bd57f0c3e5763c5c5e8c0d5f" },
    .{ .name = "b836ee594e8535819b45d028db1aac04.bundle", .hash = "2bbf9d29adf0af9bfc92236840f032edfcf122e49beeebbfb5bb895692dd1047" },
    .{ .name = "b8a3afae8f7a768885bb17e77e62d89e.bundle", .hash = "21275ed6306eba3847e09f613df9e37d76d5a7e494a47cf064fb8d3fddd35b3a" },
    .{ .name = "b99d0a3b0520bf4e7f088dff3185bf3b.bundle", .hash = "468a91b443b619d62dd1133729cc754fb10f858ce1ba0e3f98001fc89d745034" },
    .{ .name = "bbed2f645fc8fc5e289661775f7b449d.bundle", .hash = "906622c6bf89ed369d66a83db683e74ebc6598aca6972516025630c57cf7f4b2" },
    .{ .name = "bccb9f3adc1e85f40730d45a21ed02b9.bundle", .hash = "4be79a55170a6fbee3175e2fcdeab0a61789e9cffc10279466e88e7a43c0dd75" },
    .{ .name = "be2f279a7770773a0b40e2affc558ab0.bundle", .hash = "e427b7464dce7a5864bd9315400711f26b62ca83ba99a207783d066e3b94f254" },
    .{ .name = "c04fed77da859727ce18b3ea8b384858.bundle", .hash = "bb797faad004ec2540f3d47e5a42b4a494d7dd788d5285c9329b5dfc6f45bb97" },
    .{ .name = "c1cc7251008f78a604e303f308525132.bundle", .hash = "49cf3d0eafa3ce89233dab54f405e7e010fec64c1f449856eabf87c44579584e" },
    .{ .name = "c564e345fc0a839bdafae67b9340abb8.bundle", .hash = "854ce63c4fef1783158fb38c7467793d8d6f6b779935e9a46ddbc0be92d105d3" },
    .{ .name = "c584b17bf26d73bc710bba0ab0450499.bundle", .hash = "ec5a9456c7e69fd3eb262e44dd18309ec6647e36e227da19d8de8ef564713963" },
    .{ .name = "c59e903a0614373dd535430f753ea410.bundle", .hash = "e1f926d73070d9bd6a235186a46f35612088735285ee2a8ba9ff76df2985ed4b" },
    .{ .name = "c6294796e2f4f82a4c3cc2d0768ebed8.bundle", .hash = "653e80f8e0e2c4f3294108b70c3563148c3d928e45e4447eb9107abb74c0f84b" },
    .{ .name = "c655023b92f96e61fb649e3208015e35.bundle", .hash = "0f139c2220ade1750690c90972778faacaedb620caaa5e3926168e49c99d21c9" },
    .{ .name = "c662ffd66ead08c7bdc0fa6b255434f4.bundle", .hash = "3d37b2b58a7f0788ea5bb0d0d4cef9c56b8e340b04caa9ba3afc3f544456c494" },
    .{ .name = "c8cdadd0332d5fe347a23ada8bc61b84.bundle", .hash = "59b742d6e412f6798ebbb0d4f06e6e129d2464b79488f998c03464b0e94fc9a4" },
    .{ .name = "c9d08bd8a3763032655ec2e7fce6d7a4.bundle", .hash = "1e6ce4d742262a54bb706c746b6512c7154f3dd205eb40948ca9d92fea8b3550" },
    .{ .name = "ca23d15f832caf3b8db2f4448d95b2a6.bundle", .hash = "6060468e2b4ddcc1db807294fddae449cd567de964b777f0373921e96470f214" },
    .{ .name = "cae99b245826df2755b99f4c0d4db71a.bundle", .hash = "fbd1da485283f392817dbe4e7970b1ee05e6de3f92e60e67b8aba7e7d5d57965" },
    .{ .name = "cb935bf38d3d83e866d32e21b9dbb627.bundle", .hash = "2970899167907975533b3d2dcbba847dc6a27cf47329175a3cdd8e5b09aa97f9" },
    .{ .name = "cc408c5776e730f06a1b16bfac18b498.bundle", .hash = "b93736638c592498f86fb9514bcf03b4031c3a8ace6c870adc2e8835ee0c8002" },
    .{ .name = "cc7d35b59bfbbb45564a0effd15b721b.bundle", .hash = "62de57e74654c95c0e2e7fb26a8031f84d9ec4b0988124f9fc3e1cb5d8402dc8" },
    .{ .name = "cf70b637e17f7d2b93e8fe5330321560.bundle", .hash = "8d37b9622fe060cb839a90d8a0bcc1a8e720f2ffe1670ba509be5738ad251041" },
    .{ .name = "cff35c978a98afa77a8a57408182c2db.bundle", .hash = "f99041480b853d51616f201bdde4de577d4a03a8156a1cb710cefb361917ba66" },
    .{ .name = "d068322478de4ed356bf9146d803e2a3.bundle", .hash = "2a83c148a4908a6f08bd39a1ab5615302766c0cd21bd076de2d5d9e88c49bef1" },
    .{ .name = "d1406149de3bb2d6c44e087f5d4c96af.bundle", .hash = "3a9b70ab3c89f0c88c4f0f1d8f8a5d43af2a5bc83d6ff8824cae30a54c2a6353" },
    .{ .name = "d248a0b66da54fd80e4623b4b956cafb.bundle", .hash = "71889d28070fec969f832c97033871237d525757d2aa52ad29e543836f83080c" },
    .{ .name = "d28657fc29a91bb08c91ad941bd9df3e.bundle", .hash = "4f8caa740e260148311e1fec45af6b69036f28a45bc050419b3fff9f3e30c3b4" },
    .{ .name = "d78df2517ea6b0421f51b10e180b8048.bundle", .hash = "6c249253b9ce3415f277fde94539da07eeefad9f632aa7e69dbc2106972c0a81" },
    .{ .name = "d9cec53a3e6becc08b4e428ce862b950.bundle", .hash = "d49c24fd284ce3b0a0fb07c6e97892496bf7391eb55755698ac63682b8cc0205" },
    .{ .name = "da0bde3626c1b0a33c74e7bdbd8fcd16.bundle", .hash = "b612d2e202f2d79503f60f601ccf4667f23efe7df1f87cc8d973c63d6e87c9aa" },
    .{ .name = "dabfb809feb48eb231015d72e26e7db3.bundle", .hash = "1ebb31b87c73903d8fc30ce4a4853fc4902311fd8f1829106d23afe2482fb5d0" },
    .{ .name = "dc3d414a4a11df57f24b11febb6b3a0d.bundle", .hash = "46315cccdcd9d31f927fa6d8e371b27110f5573a669bd6c37be1cc86f2097ce3" },
    .{ .name = "dcb4f3b8a40be1c158e4f1fd6ba1526f.bundle", .hash = "bb7c489c9c7a1aa279e75ff52d3c9b8c4550e55a72ddb1b22f4bb0903558f63d" },
    .{ .name = "dcbee226150cdf386d4dd9c43a0a3826.bundle", .hash = "137ce2f9a3bb42f9aed2ff60de13cb58ad06d43b94d01e05ba015ec67613b971" },
    .{ .name = "dd3be747c02e2593a35572765d7b33e2.bundle", .hash = "a7f61a07267dc1563647cd1761dc27ce959eda3e48345dc46d1abdba44a3c6bc" },
    .{ .name = "dd3f6f9fb5494e84b18468aa292cdb88.bundle", .hash = "8b55af413f1217b565b9400e2cd9b04d8f88a6340ee6f0fa6f94adc012d57611" },
    .{ .name = "ddd544b1e44cc31408a9832602348ca0.bundle", .hash = "e69b672b6e8a5d7f44cfc8e56fc8a26c83209d37fa2517523b9e9383f3fa2ef4" },
    .{ .name = "df8f6df6fcd02c165d9583d37b8af231.bundle", .hash = "1912460798daf70337fc917b1f2c2a4505e49013cfa2355cfae80bc462fa9a6f" },
    .{ .name = "e1744afb23d26ee20c03aee7d3a44043.bundle", .hash = "287bbb9806e040c3a508cac7bf53cd2dd99f7bf5cd6fb3dc37f9ce456c692880" },
    .{ .name = "e17edc83963c43dfaf7b9bba136e2142.bundle", .hash = "253cfc55cca4bf98435c9e19ec6614b3595399add9afb56fd983ee082e70ee27" },
    .{ .name = "e2965a88d848857de490acddfa251020.bundle", .hash = "ec899795c32b6b9355f7f5fdb5b2e1569d552d6b828b8a1a4af1da27d5999d32" },
    .{ .name = "e3ff90f2ac9917f7bc221cb7ca0fe30c.bundle", .hash = "87e787c33db8733a25cd3150e46d7b861d3c1edf517320b2a2486c85cf1e334f" },
    .{ .name = "e58a9af2ddb77b8d8016e221b5e35abb.bundle", .hash = "81e83b7563c00a2e37d69de63e4e7b8967b2869156493185c4908e2084c22c1a" },
    .{ .name = "e6c8a37fd163009bbdcacf8266b87189.bundle", .hash = "49aef40cffb0805e103965c3dc4073e27c138581e27ec74f16b34e6c1ace4ab4" },
    .{ .name = "e73b660cd3616bc011b1668d13a47976.bundle", .hash = "9491d6304cf2926781705e54d2e07598eacd8d6be7fdd3a6d18e189f985e26d9" },
    .{ .name = "e87f1ece0ff5d58d1a3f980c22f1b978.bundle", .hash = "0d27ecf0744065b8b379806f1155f6640310c6562693581ff938c0fb6fbf217f" },
    .{ .name = "e9e0f7288155bbbb4067f9b4b6bdf79f.bundle", .hash = "b9fe24092239322626d614d8ba51dc2d249a0255234d1e444e94d635016d0393" },
    .{ .name = "e9ebd8c1b97c507bb02038d46682c763.bundle", .hash = "0fd1f682d2fb63cae77da929da2aec17373708846cdf38675c13015b75768490" },
    .{ .name = "eaf0518fec68b0ef1b3543cf335e6f97.bundle", .hash = "80297d5f473c6b5844f3cfb77989de430b76cc6f332d416a99b3ad983613b00a" },
    .{ .name = "ec4b6bbfe676c143aac93d0cb5357a05.bundle", .hash = "ac548c10b9147e756ce56fc52e392408e116d2f039f3af011cfeff2186565218" },
    .{ .name = "edfb4a97e5cbdef280f268e6e7f6bd11.bundle", .hash = "b6d534e7917395a8a9ceebd89b344c3a1f60bedc058a8ed6ae0a6aba108881d5" },
    .{ .name = "ef8c2d482caac9093a9c0fe53a1763ae.bundle", .hash = "8c521c5bf0ddfdffeb16ab75ceb0e03b8369eac93c3fb51b21d8b34327d191c1" },
    .{ .name = "f00b4065950e51d5cfbe2773e4e5f996.bundle", .hash = "50f4002e0449407033cca2b2c105827f081462dbd2e2855dee0b85e73b9eb1d8" },
    .{ .name = "f1eb93aea68e12b212f968f7fc72dc12.bundle", .hash = "f5850d5c451f1f5567439ba7182e67a02b4ff0b01a8813efa23edd18f981528f" },
    .{ .name = "f2ab152a90f2533f928b282a0f30b5db.bundle", .hash = "0fe608d503912e78f0ba562508c6e23f2981df76c5a1909bead464d6deb9a256" },
    .{ .name = "f4b033e82e94a97fad1ae5a6872382b7.bundle", .hash = "fbda88da864483f5433a2f1791560271860e6bafa46ef5ae12b128198440ffd4" },
    .{ .name = "f67022185749cd0c7a2180a332f61a42.bundle", .hash = "83270798475a225787a09d31ad3b6203c4cb93912880082b19117d259f5e7013" },
    .{ .name = "f6a09d80320e6b8f4571527b22c0a960.bundle", .hash = "42df33dbecf602df67302046d4292c67b6437e343da75005428c918b5c3575f9" },
    .{ .name = "f7962913f5728a846a74a41977be5ed8.bundle", .hash = "86e7d92cc69e781b7c310c71e69576d0ecf5fb940ed3f72a3af86ca6e119dddd" },
    .{ .name = "f9faea25e761cc5ae13b7e26eaff2a81.bundle", .hash = "04157375907f59745993ec1206273ea05fa5a087d2215609d0bef60c5e577781" },
    .{ .name = "facec91d23f468c7d8a18d0d6892fad4.bundle", .hash = "0a6b90db1f85d46ffeabc961ee407e2568f9f396649330b1f596d0463df0680c" },
    .{ .name = "fbac1341aa72e372f9681aa5ff1215b9.bundle", .hash = "8b4e697937a95f99010e5ed744847dfaa83bc6d5f84bae21f61df2d5042d811d" },
    .{ .name = "fe1dff272aabb1d8a0e8365dc35762d7.bundle", .hash = "43cca6965c526fed8bf4b0f63caef0c61bb9801cb62d0ef435d59490f10f2e8c" },
};

test "stripping retains type identity and the object and reference tables" {
    var bytes: [512]u8 = @splat(0);
    std.mem.writeInt(u32, bytes[8..12], 22, .big);
    std.mem.writeInt(u64, bytes[24..32], 516, .big);
    std.mem.writeInt(u64, bytes[32..40], 512, .big);
    var stream = std.io.fixedBufferStream(bytes[48..]);
    const writer = stream.writer();
    try writer.writeAll("6000.0.78f1\x00");
    try writer.writeInt(i32, 13, .little);
    const enabled = stream.pos;
    try writer.writeByte(1);
    try writer.writeInt(u32, 1, .little);
    try writer.writeInt(i32, 1, .little);
    try writer.writeByte(0);
    try writer.writeInt(i16, -1, .little);
    try writer.writeByteNTimes(0xa5, 16);
    const tree_start = stream.pos;
    try writer.writeInt(u32, 1, .little);
    try writer.writeInt(u32, 4, .little);
    try writer.writeByteNTimes(0, 32);
    try writer.writeAll("Type");
    try writer.writeInt(u32, 1, .little);
    try writer.writeInt(u32, 0, .little);
    const tree_end = stream.pos;
    try writer.writeInt(u32, 1, .little);
    try writer.writeByteNTimes(0, std.mem.alignForward(usize, stream.pos, 4) - stream.pos);
    try writer.writeInt(i64, 17, .little);
    try writer.writeInt(u64, 0, .little);
    try writer.writeInt(u32, 4, .little);
    try writer.writeInt(i32, 0, .little);
    try writer.writeInt(u32, 1, .little);
    try writer.writeInt(i32, 3, .little);
    try writer.writeByteNTimes(0, std.mem.alignForward(usize, stream.pos, 4) - stream.pos);
    try writer.writeInt(i64, 19, .little);
    try writer.writeInt(u32, 1, .little);
    try writer.writeByte(0);
    try writer.writeByteNTimes(0x12, 16);
    try writer.writeInt(i32, 2, .little);
    try writer.writeAll("test.assets\x00");
    try writer.writeInt(u32, 0, .little);
    try writer.writeAll("retained\x00");
    std.mem.writeInt(u32, bytes[20..24], @intCast(stream.pos), .big);
    const original = bytes;
    const source = bytes[0 .. 48 + stream.pos];
    const output = try strip(std.testing.allocator, source);
    defer std.testing.allocator.free(output);
    try std.testing.expectEqualSlices(u8, &original, &bytes);
    try std.testing.expectEqual(source.len, output.len);
    try std.testing.expectEqual(@as(u8, 0), output[48 + enabled]);
    try std.testing.expectEqualSlices(u8, source[48 .. 48 + enabled], output[48 .. 48 + enabled]);
    try std.testing.expectEqualSlices(u8, source[49 + enabled .. 48 + tree_start], output[49 + enabled .. 48 + tree_start]);
    try std.testing.expectEqualSlices(u8, source[48 + tree_end ..], output[48 + tree_start .. 48 + stream.pos - (tree_end - tree_start)]);
    try std.testing.expectEqual(@as(u64, 512), std.mem.readInt(u64, output[32..40], .big));
    try std.testing.expectEqual(stream.pos - (tree_end - tree_start), std.mem.readInt(u32, output[20..24], .big));
    const again = try strip(std.testing.allocator, output);
    defer std.testing.allocator.free(again);
    try std.testing.expectEqualSlices(u8, output[0..again.len], again);
    for (0..source.len) |length| {
        if (strip(std.testing.allocator, source[0..length])) |unexpected| {
            std.testing.allocator.free(unexpected);
            return error.AcceptedTruncatedMetadata;
        } else |_| {}
    }
}

test "stripping rejects unsupported format and oversized metadata" {
    var bytes: [48]u8 = @splat(0);
    try std.testing.expectError(error.UnsupportedSerializedFile, strip(std.testing.allocator, &bytes));
    std.mem.writeInt(u32, bytes[8..12], 22, .big);
    std.mem.writeInt(u32, bytes[20..24], 4 * 1024 * 1024 + 1, .big);
    try std.testing.expectError(error.InvalidMetadataSize, strip(std.testing.allocator, &bytes));
    bytes[16] = 1;
    try std.testing.expectError(error.UnsupportedSerializedFile, strip(std.testing.allocator, &bytes));
}

test "selection retains object identities, relocates a grown object and appends an external" {
    var bytes = [_]u8{0} ** 1024;
    std.mem.writeInt(u32, bytes[8..12], 22, .big);
    std.mem.writeInt(u64, bytes[24..32], 1036, .big);
    std.mem.writeInt(u64, bytes[32..40], 1024, .big);
    var stream = std.io.fixedBufferStream(bytes[48..]);
    const writer = stream.writer();
    try writer.writeAll("6000.0.78f1\x00");
    try writer.writeInt(i32, 13, .little);
    try writer.writeByte(1);
    try writer.writeInt(u32, 1, .little);
    try writer.writeInt(i32, 1, .little);
    try writer.writeByte(0);
    try writer.writeInt(i16, -1, .little);
    try writer.writeByteNTimes(0xa5, 16);
    const table = stream.pos;
    try writer.writeInt(u32, 2, .little);
    try writer.writeInt(u32, 4, .little);
    try writer.writeByteNTimes(0, 64);
    try writer.writeAll("Type");
    try writer.writeInt(u32, 0, .little);
    try writer.writeInt(u32, 3, .little);
    try writer.writeByteNTimes(0, std.mem.alignForward(usize, stream.pos, 4) - stream.pos);
    for ([_]i64{ 17, 19, 23 }, 0..) |id, index| {
        try writer.writeInt(i64, id, .little);
        try writer.writeInt(u64, index * 4, .little);
        try writer.writeInt(u32, 4, .little);
        try writer.writeInt(i32, 0, .little);
    }
    try writer.writeInt(u32, 1, .little);
    try writer.writeInt(i32, 3, .little);
    try writer.writeByteNTimes(0, std.mem.alignForward(usize, stream.pos, 4) - stream.pos);
    try writer.writeInt(i64, 19, .little);
    try writer.writeInt(u32, 1, .little);
    try writer.writeByte(0);
    try writer.writeByteNTimes(0x12, 16);
    try writer.writeInt(i32, 2, .little);
    try writer.writeAll("test.assets\x00");
    try writer.writeInt(u32, 0, .little);
    try writer.writeAll("retained\x00");
    std.mem.writeInt(u32, bytes[20..24], @intCast(stream.pos), .big);
    const source = bytes[0 .. 48 + stream.pos];
    const selection = Selection{ .keep = &.{ false, true, true }, .replacements = &.{.{ .index = 2, .offset = 1000, .size = 24 }}, .added_external = "archive:/shell/shell", .file_size = 2048 };
    const output = try select(std.testing.allocator, source, selection);
    defer std.testing.allocator.free(output);
    try std.testing.expectEqual(@as(u64, 1024), std.mem.readInt(u64, output[32..40], .big));
    try std.testing.expectEqual(@as(u64, 2048), std.mem.readInt(u64, output[24..32], .big));
    var input = Cursor{ .bytes = output[48..], .position = table };
    try std.testing.expectEqual(@as(u32, 2), try input.integer(u32));
    try input.align4();
    try std.testing.expectEqual(@as(i64, 19), try input.integer(i64));
    try std.testing.expectEqual(@as(u64, 4), try input.integer(u64));
    try std.testing.expectEqual(@as(u32, 4), try input.integer(u32));
    try std.testing.expectEqual(@as(i32, 0), try input.integer(i32));
    try std.testing.expectEqual(@as(i64, 23), try input.integer(i64));
    try std.testing.expectEqual(@as(u64, 1000), try input.integer(u64));
    try std.testing.expectEqual(@as(u32, 24), try input.integer(u32));
    try std.testing.expectEqual(@as(i32, 0), try input.integer(i32));
    try std.testing.expectEqual(@as(u32, 1), try input.integer(u32));
    try std.testing.expectEqual(@as(i32, 3), try input.integer(i32));
    try input.align4();
    try std.testing.expectEqual(@as(i64, 19), try input.integer(i64));
    try std.testing.expectEqual(@as(u32, 2), try input.integer(u32));
    try std.testing.expectEqualStrings("\x00", try input.string());
    const original_external = try input.take(20);
    for (original_external[0..16]) |byte| try std.testing.expectEqual(@as(u8, 0x12), byte);
    try std.testing.expectEqualStrings("test.assets\x00", try input.string());
    try std.testing.expectEqualStrings("\x00", try input.string());
    for (try input.take(20)) |byte| try std.testing.expectEqual(@as(u8, 0), byte);
    try std.testing.expectEqualStrings("archive:/shell/shell\x00", try input.string());
    try std.testing.expectEqual(@as(u32, 0), try input.integer(u32));
    try std.testing.expectEqualStrings("retained\x00", try input.string());
    const additions = [_]Addition{.{ .id = 24, .offset = 1200, .size = 32, .type_index = 0 }};
    const appended = try select(std.testing.allocator, source, .{
        .keep = selection.keep,
        .added_objects = &additions,
        .file_size = 3072,
    });
    defer std.testing.allocator.free(appended);
    var appended_input = Cursor{ .bytes = appended[48..], .position = table };
    try std.testing.expectEqual(@as(u32, 3), try appended_input.integer(u32));
    try appended_input.align4();
    _ = try appended_input.take(48);
    try std.testing.expectEqual(@as(i64, 24), try appended_input.integer(i64));
    try std.testing.expectEqual(@as(u64, 1200), try appended_input.integer(u64));
    try std.testing.expectEqual(@as(u32, 32), try appended_input.integer(u32));
    try std.testing.expectEqual(@as(u32, 0), try appended_input.integer(u32));
    try std.testing.expectEqual(@as(u32, 1), try appended_input.integer(u32));
    const only_added = try select(std.testing.allocator, source, .{
        .keep = &.{ false, false, false },
        .added_objects = &additions,
        .file_size = 3072,
    });
    defer std.testing.allocator.free(only_added);
    var only_input = Cursor{ .bytes = only_added[48..], .position = table };
    try std.testing.expectEqual(@as(u32, 1), try only_input.integer(u32));
    try only_input.align4();
    try std.testing.expectEqual(@as(i64, 24), try only_input.integer(i64));
    const mesh_hash = [_]u8{0x34} ** 16;
    const mesh_output = try select(std.testing.allocator, source, .{
        .keep = selection.keep,
        .added_types = &.{.{ .class = 43, .hash = mesh_hash }},
        .added_objects = &.{.{ .id = 24, .offset = 1200, .size = 32, .type_index = 1 }},
        .file_size = 3072,
    });
    defer std.testing.allocator.free(mesh_output);
    var mesh_input = Cursor{ .bytes = mesh_output[48..] };
    _ = try mesh_input.string();
    _ = try mesh_input.take(5);
    try std.testing.expectEqual(@as(u32, 2), try mesh_input.integer(u32));
    try std.testing.expectEqualSlices(u8, source[48 + mesh_input.position ..][0..23], try mesh_input.take(23));
    try std.testing.expectEqual(@as(i32, 43), try mesh_input.integer(i32));
    try std.testing.expectEqual(@as(u8, 0), try mesh_input.integer(u8));
    try std.testing.expectEqual(@as(i16, -1), try mesh_input.integer(i16));
    try std.testing.expectEqualSlices(u8, &mesh_hash, try mesh_input.take(16));
    try std.testing.expectEqual(@as(u32, 3), try mesh_input.integer(u32));
    try mesh_input.align4();
    _ = try mesh_input.take(48);
    try std.testing.expectEqual(@as(i64, 24), try mesh_input.integer(i64));
    _ = try mesh_input.take(12);
    try std.testing.expectEqual(@as(u32, 1), try mesh_input.integer(u32));
    for ([_]i32{ -1, 0, 114 }) |class|
        try std.testing.expectError(error.InvalidSelection, select(std.testing.allocator, source, .{
            .keep = selection.keep,
            .added_types = &.{.{ .class = class, .hash = mesh_hash }},
        }));
    try std.testing.expectError(error.InvalidSelection, select(std.testing.allocator, source, .{
        .keep = selection.keep,
        .added_objects = &.{.{ .id = 23, .offset = 1200, .size = 32, .type_index = 0 }},
        .file_size = 2048,
    }));
    try std.testing.expectError(error.InvalidSelection, select(std.testing.allocator, source, .{
        .keep = selection.keep,
        .added_objects = &.{.{ .id = 24, .offset = 1200, .size = 32, .type_index = 1 }},
        .file_size = 2048,
    }));
    try std.testing.expectError(error.InvalidSelection, select(std.testing.allocator, source, .{
        .keep = selection.keep,
        .added_objects = &.{.{ .id = 24, .offset = 2044, .size = 8, .type_index = 0 }},
        .file_size = 2048,
    }));
    try std.testing.expectError(error.InvalidSelection, select(std.testing.allocator, source, .{
        .keep = selection.keep,
        .replacements = &.{.{ .index = 2, .offset = 1000, .size = 24, .type_index = 1 }},
        .file_size = 2048,
    }));
    try std.testing.expectError(error.InvalidSelection, select(std.testing.allocator, source, .{ .keep = &.{true} }));
    try std.testing.expectError(error.InvalidSelection, select(std.testing.allocator, source, .{ .keep = selection.keep, .replacements = &.{.{ .index = 0, .offset = 0, .size = 4 }} }));
    try std.testing.expectError(error.InvalidSelection, select(std.testing.allocator, source, .{ .keep = selection.keep, .replacements = &.{.{ .index = 2, .offset = 12, .size = 4 }} }));
    try std.testing.expectError(error.InvalidSelection, select(std.testing.allocator, source, .{ .keep = selection.keep, .added_external = "bad\x00path" }));
    try std.testing.expectError(error.InvalidSelection, select(std.testing.allocator, source, .{ .keep = selection.keep, .file_size = 512 }));
    const replacements = [_]Replacement{
        .{ .index = 1, .offset = 100, .size = 12 },
        .{ .index = 2, .offset = 1000, .size = 24 },
    };
    const ordered = try select(std.testing.allocator, source, .{ .keep = selection.keep, .replacements = &replacements, .file_size = 2048 });
    defer std.testing.allocator.free(ordered);
    const reversed = try select(std.testing.allocator, source, .{ .keep = selection.keep, .replacements = &.{ replacements[1], replacements[0] }, .file_size = 2048 });
    defer std.testing.allocator.free(reversed);
    try std.testing.expectEqualSlices(u8, ordered, reversed);
    try std.testing.expectError(error.InvalidSelection, select(std.testing.allocator, source, .{ .keep = selection.keep, .replacements = &.{ replacements[0], replacements[0] }, .file_size = 2048 }));
}
