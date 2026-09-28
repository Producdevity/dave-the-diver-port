const std = @import("std");
const elf = std.elf;
const posix = std.posix;

pub const Resolver = struct {
    context: ?*anyopaque = null,
    lookup: *const fn (?*anyopaque, [:0]const u8) ?usize,
};

pub fn validateHeader(header: elf.Elf64_Ehdr) !void {
    if (!std.mem.eql(u8, header.e_ident[0..4], "\x7fELF")) return error.InvalidElf;
    if (header.e_ident[4] != 2 or header.e_ident[5] != 1 or header.e_ident[6] != 1)
        return error.UnsupportedElfFormat;
    if (header.e_machine != .AARCH64 or header.e_type != elf.ET.DYN)
        return error.UnsupportedElfTarget;
    if (header.e_version != 1 or header.e_ehsize != @sizeOf(elf.Elf64_Ehdr) or
        header.e_phentsize != @sizeOf(elf.Elf64_Phdr) or header.e_phnum == 0 or header.e_phnum > 32)
        return error.InvalidElfHeader;
}

pub fn validateSegment(segment: elf.Elf64_Phdr, file_size: u64, page: u64) !void {
    if (segment.p_filesz > segment.p_memsz or segment.p_offset > file_size or
        segment.p_filesz > file_size - segment.p_offset)
        return error.InvalidElfSegment;
    if (segment.p_vaddr > std.math.maxInt(u64) - segment.p_memsz)
        return error.InvalidElfSegment;
    if (segment.p_align > 1 and (!std.math.isPowerOfTwo(segment.p_align) or
        segment.p_vaddr % segment.p_align != segment.p_offset % segment.p_align))
        return error.InvalidElfAlignment;
    if (segment.p_vaddr % page != segment.p_offset % page) return error.InvalidElfAlignment;
    if (segment.p_flags & (elf.PF_W | elf.PF_X) == (elf.PF_W | elf.PF_X))
        return error.WritableExecutableSegment;
}

pub const Image = struct {
    mapping: []align(std.heap.page_size_min) u8,
    headers: [32]elf.Elf64_Phdr,
    header_count: usize,
    strings: []const u8 = &.{},
    dynamic: []align(1) const elf.Elf64_Dyn = &.{},
    soname: ?[:0]const u8 = null,
    symbols: []align(1) const elf.Elf64_Sym = &.{},
    gnu_hash: ?GnuHash = null,
    sysv_hash: ?SysvHash = null,
    relocations: []align(1) const elf.Elf64_Rela = &.{},
    plt: []align(1) const elf.Elf64_Rela = &.{},
    constructors: []align(1) const usize = &.{},
    finalizers: []align(1) const usize = &.{},
    linked: bool = false,
    initialized: bool = false,
    finalized: bool = false,

    const GnuHash = struct {
        bloom: []align(1) const u64,
        shift: u5,
        buckets: []align(1) const u32,
        chains: []align(1) const u32,
        first: u32,
    };
    const SysvHash = struct {
        buckets: []align(1) const u32,
        chains: []align(1) const u32,
    };

    pub fn open(path: []const u8) !Image {
        var file = try std.fs.cwd().openFile(path, .{});
        defer file.close();
        const file_size: u64 = @intCast((try posix.fstat(file.handle)).size);
        var header: elf.Elf64_Ehdr = undefined;
        if (try file.preadAll(std.mem.asBytes(&header), 0) != @sizeOf(@TypeOf(header)))
            return error.TruncatedElf;
        try validateHeader(header);
        var headers: [32]elf.Elf64_Phdr = undefined;
        const header_bytes = std.mem.sliceAsBytes(headers[0..header.e_phnum]);
        if (header.e_phoff > file_size or header_bytes.len > file_size - header.e_phoff)
            return error.TruncatedElf;
        if (try file.preadAll(header_bytes, header.e_phoff) != header_bytes.len)
            return error.TruncatedElf;
        const page = std.heap.pageSize();
        var end: usize = 0;
        var dynamic: ?elf.Elf64_Phdr = null;
        for (headers[0..header.e_phnum], 0..) |segment, index| {
            if (segment.p_type == elf.PT_TLS) return error.UnsupportedElfTls;
            if (segment.p_type == elf.PT_DYNAMIC) dynamic = segment;
            if (segment.p_type != elf.PT_LOAD) continue;
            try validateSegment(segment, file_size, page);
            if (segment.p_vaddr + segment.p_memsz > 1024 * 1024 * 1024) return error.InvalidElfSize;
            for (headers[0..index]) |previous| {
                if (previous.p_type != elf.PT_LOAD or previous.p_memsz == 0 or segment.p_memsz == 0) continue;
                if (std.mem.alignBackward(usize, segment.p_vaddr, page) < std.mem.alignForward(usize, previous.p_vaddr + previous.p_memsz, page) and
                    std.mem.alignBackward(usize, previous.p_vaddr, page) < std.mem.alignForward(usize, segment.p_vaddr + segment.p_memsz, page))
                    return error.OverlappingElfSegments;
            }
            end = @max(end, segment.p_vaddr + segment.p_memsz);
        }
        if (end == 0 or end > 1024 * 1024 * 1024) return error.InvalidElfSize;
        const mapping = try posix.mmap(null, std.mem.alignForward(usize, end, page), posix.PROT.NONE, .{ .TYPE = .PRIVATE, .ANONYMOUS = true }, -1, 0);
        errdefer posix.munmap(mapping);
        for (headers[0..header.e_phnum]) |segment| {
            if (segment.p_type != elf.PT_LOAD or segment.p_memsz == 0) continue;
            const start = std.mem.alignBackward(usize, segment.p_vaddr, page);
            const file_end = segment.p_vaddr + segment.p_filesz;
            const memory_end = std.mem.alignForward(usize, segment.p_vaddr + segment.p_memsz, page);
            var anonymous_start = start;
            if (segment.p_filesz != 0) {
                anonymous_start = std.mem.alignForward(usize, file_end, page);
                _ = try posix.mmap(@alignCast(mapping.ptr + start), anonymous_start - start, posix.PROT.READ | posix.PROT.WRITE, .{ .TYPE = .PRIVATE, .FIXED = true }, file.handle, std.mem.alignBackward(u64, segment.p_offset, page));
                if (segment.p_memsz > segment.p_filesz)
                    @memset(mapping[file_end..@min(anonymous_start, segment.p_vaddr + segment.p_memsz)], 0);
            }
            if (memory_end > anonymous_start) {
                _ = try posix.mmap(@alignCast(mapping.ptr + anonymous_start), memory_end - anonymous_start, posix.PROT.READ | posix.PROT.WRITE, .{ .TYPE = .PRIVATE, .ANONYMOUS = true, .FIXED = true }, -1, 0);
            }
        }
        var image = Image{ .mapping = mapping, .headers = headers, .header_count = header.e_phnum };
        try image.readDynamic(dynamic orelse return error.MissingElfDynamic);
        return image;
    }

    pub fn close(self: *Image) void {
        // Guest threads and registered callbacks must be stopped before unmapping.
        posix.munmap(self.mapping);
        self.* = undefined;
    }

    fn bytes(self: *const Image, address: usize, size: usize) ![]u8 {
        for (self.headers[0..self.header_count]) |segment| {
            if (segment.p_type != elf.PT_LOAD or address < segment.p_vaddr) continue;
            const offset = address - segment.p_vaddr;
            if (offset <= segment.p_memsz and size <= segment.p_memsz - offset)
                return self.mapping[address..][0..size];
        }
        return error.ElfAddressOutOfBounds;
    }

    fn array(self: *const Image, comptime T: type, address: usize, size: usize) ![]align(1) T {
        if (size % @sizeOf(T) != 0) return error.InvalidElfTable;
        return std.mem.bytesAsSlice(T, try self.bytes(address, size));
    }

    fn readDynamic(self: *Image, dynamic: elf.Elf64_Phdr) !void {
        const tags = try self.array(elf.Elf64_Dyn, dynamic.p_vaddr, dynamic.p_memsz);
        var strings: usize = 0;
        var string_size: usize = 0;
        var symbols: usize = 0;
        var rela: usize = 0;
        var rela_size: usize = 0;
        var plt: usize = 0;
        var plt_size: usize = 0;
        var init: usize = 0;
        var init_size: usize = 0;
        var fini: usize = 0;
        var fini_size: usize = 0;
        var hash: usize = 0;
        var gnu_hash: usize = 0;
        for (tags) |tag| {
            const value = tag.d_val;
            switch (tag.d_tag) {
                elf.DT_NULL => break,
                elf.DT_STRTAB => strings = value,
                elf.DT_STRSZ => string_size = value,
                elf.DT_SYMTAB => symbols = value,
                elf.DT_SYMENT => if (value != @sizeOf(elf.Elf64_Sym)) {
                    return error.InvalidElfTable;
                },
                elf.DT_RELA => rela = value,
                elf.DT_RELASZ => rela_size = value,
                elf.DT_RELAENT => if (value != @sizeOf(elf.Elf64_Rela)) {
                    return error.InvalidElfTable;
                },
                elf.DT_JMPREL => plt = value,
                elf.DT_PLTRELSZ => plt_size = value,
                elf.DT_PLTREL => if (value != elf.DT_RELA) {
                    return error.UnsupportedElfRelocations;
                },
                elf.DT_INIT_ARRAY => init = value,
                elf.DT_INIT_ARRAYSZ => init_size = value,
                elf.DT_FINI_ARRAY => fini = value,
                elf.DT_FINI_ARRAYSZ => fini_size = value,
                elf.DT_HASH => hash = value,
                elf.DT_GNU_HASH => gnu_hash = value,
                elf.DT_REL, elf.DT_RELR, 0x6000000f, 0x60000011 => return error.UnsupportedElfRelocations,
                elf.DT_INIT, elf.DT_FINI => return error.UnsupportedElfLifecycleFunction,
                else => {},
            }
        }
        self.strings = try self.bytes(strings, string_size);
        self.dynamic = tags;
        for (tags) |tag| {
            if (tag.d_tag == elf.DT_NULL) break;
            if (tag.d_tag == elf.DT_SONAME) self.soname = try self.stringAt(tag.d_val);
            if (tag.d_tag == elf.DT_NEEDED) _ = try self.stringAt(tag.d_val);
        }
        var count: usize = 0;
        if (hash != 0) {
            count = (try self.array(u32, hash, 8))[1];
        } else if (gnu_hash != 0) {
            const h = try self.array(u32, gnu_hash, 16);
            const bucket_address = gnu_hash + 16 + @as(usize, h[2]) * 8;
            const buckets = try self.array(u32, bucket_address, @as(usize, h[0]) * 4);
            count = h[1];
            for (buckets) |bucket| {
                if (bucket < h[1]) continue;
                var index: usize = bucket;
                while (true) : (index += 1) {
                    const chain = try self.array(u32, bucket_address + buckets.len * 4 + (index - h[1]) * 4, 4);
                    count = @max(count, index + 1);
                    if (chain[0] & 1 != 0) break;
                }
            }
        } else return error.MissingElfHash;
        self.symbols = try self.array(elf.Elf64_Sym, symbols, count * @sizeOf(elf.Elf64_Sym));
        if (gnu_hash != 0) {
            const h = try self.array(u32, gnu_hash, 16);
            if (h[0] == 0 or !std.math.isPowerOfTwo(h[2]) or h[3] >= 32 or h[1] > count)
                return error.InvalidElfHash;
            const bloom_size = @as(usize, h[2]) * 8;
            const bucket_size = @as(usize, h[0]) * 4;
            self.gnu_hash = .{
                .bloom = try self.array(u64, gnu_hash + 16, bloom_size),
                .shift = @intCast(h[3]),
                .buckets = try self.array(u32, gnu_hash + 16 + bloom_size, bucket_size),
                .chains = try self.array(u32, gnu_hash + 16 + bloom_size + bucket_size, (count - h[1]) * 4),
                .first = h[1],
            };
        }
        if (hash != 0) {
            const h = try self.array(u32, hash, 8);
            if (h[0] == 0) return error.InvalidElfHash;
            const bucket_size = @as(usize, h[0]) * 4;
            self.sysv_hash = .{
                .buckets = try self.array(u32, hash + 8, bucket_size),
                .chains = try self.array(u32, hash + 8 + bucket_size, count * 4),
            };
        }
        if (rela_size != 0) self.relocations = try self.array(elf.Elf64_Rela, rela, rela_size);
        if (plt_size != 0) self.plt = try self.array(elf.Elf64_Rela, plt, plt_size);
        if (init_size != 0) self.constructors = try self.array(usize, init, init_size);
        if (fini_size != 0) self.finalizers = try self.array(usize, fini, fini_size);
    }

    pub fn symbolName(self: *const Image, symbol: elf.Elf64_Sym) ![:0]const u8 {
        return self.stringAt(symbol.st_name);
    }

    fn stringAt(self: *const Image, offset: usize) ![:0]const u8 {
        if (offset >= self.strings.len) return error.InvalidElfString;
        const tail = self.strings[offset..];
        const end = std.mem.indexOfScalar(u8, tail, 0) orelse return error.InvalidElfString;
        return tail[0..end :0];
    }

    pub const Dependencies = struct {
        image: *const Image,
        index: usize = 0,

        pub fn next(self: *Dependencies) !?[:0]const u8 {
            while (self.index < self.image.dynamic.len) {
                const tag = self.image.dynamic[self.index];
                self.index += 1;
                if (tag.d_tag == elf.DT_NULL) {
                    self.index = self.image.dynamic.len;
                    return null;
                }
                if (tag.d_tag == elf.DT_NEEDED) return try self.image.stringAt(tag.d_val);
            }
            return null;
        }
    };

    pub fn dependencies(self: *const Image) Dependencies {
        return .{ .image = self };
    }

    pub fn findSymbol(self: *const Image, name: []const u8) !?usize {
        for (self.symbols) |symbol| {
            if (symbol.st_shndx != elf.SHN_UNDEF and std.mem.eql(u8, try self.symbolName(symbol), name))
                return try self.symbolAddress(symbol);
        }
        return null;
    }

    pub fn findExport(self: *const Image, name: []const u8) !?usize {
        if (self.gnu_hash) |table| {
            var hash: u32 = 5381;
            for (name) |byte| hash = hash *% 33 +% byte;
            const bloom = table.bloom[(hash / 64) & (table.bloom.len - 1)];
            const mask = (@as(u64, 1) << @as(u6, @truncate(hash))) |
                (@as(u64, 1) << @as(u6, @truncate(hash >> table.shift)));
            if (bloom & mask != mask) return null;
            var index: usize = table.buckets[hash % table.buckets.len];
            if (index == 0) return null;
            if (index < table.first) return error.InvalidElfHash;
            while (index < self.symbols.len and index - table.first < table.chains.len) : (index += 1) {
                const chain = table.chains[index - table.first];
                if ((chain | 1) == (hash | 1)) {
                    if (try self.matchExport(self.symbols[index], name)) |address| return address;
                }
                if (chain & 1 != 0) return null;
            }
            return error.InvalidElfHash;
        }
        if (self.sysv_hash) |table| {
            var hash: u32 = 0;
            for (name) |byte| {
                hash = (hash << 4) +% byte;
                const high = hash & 0xf0000000;
                hash ^= high >> 24;
                hash &= ~high;
            }
            var index: usize = table.buckets[hash % table.buckets.len];
            var visited: usize = 0;
            while (index != 0) : (visited += 1) {
                if (index >= self.symbols.len or index >= table.chains.len or visited >= table.chains.len)
                    return error.InvalidElfHash;
                if (try self.matchExport(self.symbols[index], name)) |address| return address;
                index = table.chains[index];
            }
            return null;
        }
        for (self.symbols) |symbol| {
            if (try self.matchExport(symbol, name)) |address| return address;
        }
        return null;
    }

    fn matchExport(self: *const Image, symbol: elf.Elf64_Sym, name: []const u8) !?usize {
        const binding = symbol.st_info >> 4;
        const visibility: elf.STV = @enumFromInt(symbol.st_other & 3);
        if (binding != elf.STB_GLOBAL and binding != elf.STB_WEAK) return null;
        if (visibility != .DEFAULT and visibility != .PROTECTED) return null;
        if (symbol.st_shndx != elf.SHN_UNDEF and std.mem.eql(u8, try self.symbolName(symbol), name))
            return try self.symbolAddress(symbol);
        return null;
    }

    fn symbolAddress(self: *const Image, symbol: elf.Elf64_Sym) !usize {
        if (symbol.st_info & 0xf == elf.STT_GNU_IFUNC) return error.UnsupportedElfIndirectFunction;
        if (symbol.st_shndx == elf.SHN_ABS) return symbol.st_value;
        // Linker markers such as end have zero size at a load segment's boundary.
        _ = try self.bytes(symbol.st_value, symbol.st_size);
        return @intFromPtr(self.mapping.ptr) + symbol.st_value;
    }

    pub fn link(self: *Image, resolver: Resolver) !void {
        if (self.linked) return error.ElfAlreadyLinked;
        var missing: usize = 0;
        for ([_][]align(1) const elf.Elf64_Rela{ self.relocations, self.plt }) |table| {
            for (table) |relocation| {
                const kind: u32 = @truncate(relocation.r_info);
                if (kind == 0) continue;
                if (kind != 1027 and kind != 1025 and kind != 1026 and kind != 257)
                    return error.UnsupportedElfRelocation;
                var writable = false;
                for (self.headers[0..self.header_count]) |segment| {
                    if (segment.p_type == elf.PT_LOAD and segment.p_flags & elf.PF_W != 0 and
                        relocation.r_offset >= segment.p_vaddr and relocation.r_offset - segment.p_vaddr < segment.p_memsz)
                        writable = true;
                }
                if (!writable) return error.ElfTextRelocation;
                const destination = try self.array(usize, relocation.r_offset, 8);
                var value: usize = @intFromPtr(self.mapping.ptr);
                if (kind != 1027) {
                    const index = relocation.r_info >> 32;
                    if (index >= self.symbols.len) return error.InvalidElfSymbol;
                    const symbol = self.symbols[index];
                    const name = try self.symbolName(symbol);
                    if (symbol.st_shndx != elf.SHN_UNDEF) {
                        value = try self.symbolAddress(symbol);
                    } else if (resolver.lookup(resolver.context, name)) |resolved| {
                        value = resolved;
                    } else if (symbol.st_info >> 4 == elf.STB_WEAK) {
                        value = 0;
                    } else {
                        missing += 1;
                        continue;
                    }
                }
                destination[0] = value +% @as(usize, @bitCast(relocation.r_addend));
            }
        }
        if (missing != 0) return error.UnresolvedElfSymbols;
        const page = std.heap.pageSize();
        for (self.headers[0..self.header_count]) |segment| {
            if (segment.p_type != elf.PT_LOAD or segment.p_memsz == 0) continue;
            var protection: u32 = 0;
            if (segment.p_flags & elf.PF_R != 0) protection |= posix.PROT.READ;
            if (segment.p_flags & elf.PF_W != 0) protection |= posix.PROT.WRITE;
            if (segment.p_flags & elf.PF_X != 0) protection |= posix.PROT.EXEC;
            const start = std.mem.alignBackward(usize, segment.p_vaddr, page);
            const end = std.mem.alignForward(usize, segment.p_vaddr + segment.p_memsz, page);
            try posix.mprotect(@alignCast(self.mapping[start..end]), protection);
        }
        for (self.headers[0..self.header_count]) |segment| {
            if (segment.p_type != elf.PT_GNU_RELRO or segment.p_memsz == 0) continue;
            _ = try self.bytes(segment.p_vaddr, segment.p_memsz);
            const start = std.mem.alignBackward(usize, segment.p_vaddr, page);
            const end = std.mem.alignForward(usize, segment.p_vaddr + segment.p_memsz, page);
            try posix.mprotect(@alignCast(self.mapping[start..end]), posix.PROT.READ);
        }
        self.linked = true;
    }

    pub fn initialize(self: *Image) !void {
        if (@import("builtin").cpu.arch != .aarch64 or @import("builtin").os.tag != .linux)
            return error.UnsupportedExecutionHost;
        if (!self.linked) return error.ElfNotLinked;
        if (self.initialized) return error.ElfAlreadyInitialized;
        for (self.constructors) |address| {
            if (address == 0 or address == std.math.maxInt(usize)) continue;
            if (!self.executable(address)) return error.InvalidElfConstructor;
        }
        self.initialized = true;
        for (self.constructors) |address| {
            if (address == 0 or address == std.math.maxInt(usize)) continue;
            const initialize_function: *const fn () callconv(.c) void = @ptrFromInt(address);
            initialize_function();
        }
    }

    // Call only after guest threads, native callbacks and JNI references are released.
    pub fn finalize(self: *Image) !void {
        if (@import("builtin").cpu.arch != .aarch64 or @import("builtin").os.tag != .linux)
            return error.UnsupportedExecutionHost;
        if (!self.initialized) return error.ElfNotInitialized;
        if (self.finalized) return error.ElfAlreadyFinalized;
        for (self.finalizers) |address| {
            if (address == 0 or address == std.math.maxInt(usize)) continue;
            if (!self.executable(address)) return error.InvalidElfFinalizer;
        }
        self.finalized = true;
        var index = self.finalizers.len;
        while (index != 0) {
            index -= 1;
            const address = self.finalizers[index];
            if (address == 0 or address == std.math.maxInt(usize)) continue;
            const finalize_function: *const fn () callconv(.c) void = @ptrFromInt(address);
            finalize_function();
        }
    }

    fn executable(self: *const Image, address: usize) bool {
        for (self.headers[0..self.header_count]) |segment| {
            const start = @intFromPtr(self.mapping.ptr) + segment.p_vaddr;
            if (segment.p_type == elf.PT_LOAD and segment.p_flags & elf.PF_X != 0 and
                address >= start and address - start < segment.p_memsz) return true;
        }
        return false;
    }
};

test "accepts only little-endian AArch64 shared objects" {
    var header = std.mem.zeroes(elf.Elf64_Ehdr);
    @memcpy(header.e_ident[0..7], "\x7fELF\x02\x01\x01");
    header.e_machine = .AARCH64;
    header.e_type = elf.ET.DYN;
    header.e_version = 1;
    header.e_ehsize = @sizeOf(elf.Elf64_Ehdr);
    header.e_phentsize = @sizeOf(elf.Elf64_Phdr);
    header.e_phnum = 4;
    try validateHeader(header);
    header.e_machine = .ARM;
    try std.testing.expectError(error.UnsupportedElfTarget, validateHeader(header));
    header.e_machine = .AARCH64;
    header.e_ident[5] = 2;
    try std.testing.expectError(error.UnsupportedElfFormat, validateHeader(header));
}

test "rejects unterminated names and addresses outside load segments" {
    var memory: [4096]u8 align(std.heap.page_size_min) = @splat(0);
    var image = Image{ .mapping = &memory, .headers = undefined, .header_count = 1 };
    image.headers[0] = std.mem.zeroes(elf.Elf64_Phdr);
    image.headers[0].p_type = elf.PT_LOAD;
    image.headers[0].p_memsz = memory.len;
    image.strings = "broken";
    const symbol = std.mem.zeroes(elf.Elf64_Sym);
    try std.testing.expectError(error.InvalidElfString, image.symbolName(symbol));
    try std.testing.expectError(error.ElfAddressOutOfBounds, image.bytes(4090, 8));
    try std.testing.expectError(error.ElfAddressOutOfBounds, image.bytes(std.math.maxInt(usize), 1));
}

test "zero-size linker markers may name the end of a load segment" {
    var memory: [4096]u8 align(std.heap.page_size_min) = @splat(0);
    var image = Image{ .mapping = &memory, .headers = undefined, .header_count = 1 };
    image.headers[0] = std.mem.zeroes(elf.Elf64_Phdr);
    image.headers[0].p_type = elf.PT_LOAD;
    image.headers[0].p_memsz = memory.len;
    var symbol = std.mem.zeroes(elf.Elf64_Sym);
    symbol.st_shndx = 1;
    symbol.st_value = memory.len;
    try std.testing.expectEqual(@intFromPtr(&memory) + memory.len, try image.symbolAddress(symbol));
    symbol.st_size = 1;
    try std.testing.expectError(error.ElfAddressOutOfBounds, image.symbolAddress(symbol));
    symbol.st_size = 0;
    symbol.st_value += 1;
    try std.testing.expectError(error.ElfAddressOutOfBounds, image.symbolAddress(symbol));
}

test "unresolved imports leave the image unlinked and the destination unchanged" {
    var memory: [4096]u8 align(std.heap.page_size_min) = @splat(0);
    var image = Image{ .mapping = &memory, .headers = undefined, .header_count = 1 };
    image.headers[0] = std.mem.zeroes(elf.Elf64_Phdr);
    image.headers[0].p_type = elf.PT_LOAD;
    image.headers[0].p_flags = elf.PF_R | elf.PF_W;
    image.headers[0].p_memsz = memory.len;
    image.strings = "missing\x00";
    var symbol = std.mem.zeroes(elf.Elf64_Sym);
    symbol.st_info = elf.STB_GLOBAL << 4;
    image.symbols = &.{symbol};
    image.plt = &.{.{ .r_offset = 32, .r_info = 1026, .r_addend = 0 }};
    const resolver = struct {
        fn lookup(_: ?*anyopaque, _: [:0]const u8) ?usize {
            return null;
        }
    };
    try std.testing.expectError(error.UnresolvedElfSymbols, image.link(.{ .lookup = resolver.lookup }));
    try std.testing.expect(!image.linked);
    try std.testing.expectEqual(@as(u64, 0), std.mem.readInt(u64, memory[32..40], .little));
}

test "GNU export lookup preserves visibility and checks chain bounds" {
    var memory: [4096]u8 align(std.heap.page_size_min) = @splat(0);
    var image = Image{ .mapping = &memory, .headers = undefined, .header_count = 0 };
    image.strings = "\x00value\x00other\x00";
    var symbols = [_]elf.Elf64_Sym{std.mem.zeroes(elf.Elf64_Sym)} ** 4;
    for (symbols[1..], 1..) |*symbol, index| {
        symbol.st_name = 1;
        symbol.st_info = elf.STB_GLOBAL << 4;
        symbol.st_shndx = elf.SHN_ABS;
        symbol.st_value = index * 16;
    }
    symbols[1].st_other = @intFromEnum(elf.STV.HIDDEN);
    symbols[2].st_shndx = elf.SHN_UNDEF;
    symbols[3].st_info = elf.STB_WEAK << 4;
    symbols[3].st_other = @intFromEnum(elf.STV.PROTECTED);
    image.symbols = &symbols;
    var hash: u32 = 5381;
    for ("value") |byte| hash = hash *% 33 +% byte;
    var chains = [_]u32{ hash & ~@as(u32, 1), hash & ~@as(u32, 1), hash | 1 };
    var buckets = [_]u32{1};
    var bloom = [_]u64{std.math.maxInt(u64)};
    image.gnu_hash = .{ .bloom = &bloom, .shift = 5, .buckets = &buckets, .chains = &chains, .first = 1 };
    try std.testing.expectEqual(@as(?usize, 48), try image.findExport("value"));
    try std.testing.expectEqual(@as(?usize, null), try image.findExport("absent"));
    symbols[3].st_name = 7;
    try std.testing.expectEqual(@as(?usize, null), try image.findExport("value"));
    chains[2] &= ~@as(u32, 1);
    try std.testing.expectError(error.InvalidElfHash, image.findExport("value"));
    buckets[0] = 99;
    try std.testing.expectError(error.InvalidElfHash, image.findExport("value"));
    bloom[0] = 0;
    try std.testing.expectEqual(@as(?usize, null), try image.findExport("value"));
}

test "SysV export lookup rejects cyclic and out of bounds chains" {
    var memory: [4096]u8 align(std.heap.page_size_min) = @splat(0);
    var image = Image{ .mapping = &memory, .headers = undefined, .header_count = 0 };
    image.strings = "\x00value\x00";
    var symbols = [_]elf.Elf64_Sym{std.mem.zeroes(elf.Elf64_Sym)} ** 2;
    symbols[1] = .{ .st_name = 1, .st_info = elf.STB_GLOBAL << 4, .st_other = 0, .st_shndx = elf.SHN_ABS, .st_value = 42, .st_size = 0 };
    image.symbols = &symbols;
    var chains = [_]u32{ 0, 0 };
    image.sysv_hash = .{ .buckets = &.{1}, .chains = &chains };
    try std.testing.expectEqual(@as(?usize, 42), try image.findExport("value"));
    try std.testing.expectEqual(@as(?usize, null), try image.findExport("absent"));
    chains[1] = 1;
    try std.testing.expectError(error.InvalidElfHash, image.findExport("absent"));
    chains[1] = 2;
    try std.testing.expectError(error.InvalidElfHash, image.findExport("absent"));
}

test "rejects truncated, overflowing, misaligned and writable executable segments" {
    var segment = std.mem.zeroes(elf.Elf64_Phdr);
    segment.p_filesz = 32;
    segment.p_memsz = 64;
    segment.p_align = 4096;
    try validateSegment(segment, 32, 4096);
    try std.testing.expectError(error.InvalidElfSegment, validateSegment(segment, 31, 4096));
    segment.p_vaddr = std.math.maxInt(u64) - 15;
    try std.testing.expectError(error.InvalidElfSegment, validateSegment(segment, 32, 4096));
    segment.p_vaddr = 1;
    try std.testing.expectError(error.InvalidElfAlignment, validateSegment(segment, 32, 4096));
    segment.p_vaddr = 0;
    segment.p_flags = elf.PF_W | elf.PF_X;
    try std.testing.expectError(error.WritableExecutableSegment, validateSegment(segment, 32, 4096));
}
