#ifdef NDEBUG
#error assertions_required
#endif
#include "../src/runtime/memory/managed_codec.h"
#include "../src/runtime/compressed_pages.h"
#include "../src/runtime/memory/metadata_cache.h"
#include "../src/runtime/memory/collector_reads.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
extern "C" void* page_codec_test_malloc(size_t) {
    std::abort();
}
extern "C" void* page_codec_test_calloc(size_t, size_t) {
    std::abort();
}
extern "C" void* page_codec_test_realloc(void*, size_t) {
    std::abort();
}

using Store = CompressedPages::Store<ManagedPageCodec, CompressedPages::NoRestoreScope, 1024>;
using Collector = ReadThroughCollector<Store>;
static size_t original_restore() {
    return 0;
}
static void previous(unsigned) {}
static bool eligible(uintptr_t) {
    return Collector::allowed();
}
static uint64_t expected(size_t page, size_t word) {
    return 0x5a5a000000000000ULL | (uint64_t(page) << 16) | word;
}

// Runs one trampoline the way the patched collector site does: x16/x17 pushed, the address in the
// site's base register, every other register and NZCV holding a known pattern. Afterwards all of
// x0-x28, q0-q31 and NZCV are stored to `probe_registers` (x16/x17 are restored by the site stub).
extern "C" {
uint64_t probe_registers[29 + 64 + 1];
uint64_t* probe_output = probe_registers;
uint64_t probe_saved[24];
void probe_load(uintptr_t);
void probe_scan(uintptr_t);
void probe_descriptor(uintptr_t);
void probe_load_return();
void probe_scan_return();
void probe_descriptor_return();
}
asm(R"ARM(.text
.macro PROBE_FILL
    movz x1, #0x1101
    movz x2, #0x1102
    movz x3, #0x1103
    movz x4, #0x1104
    movz x5, #0x1105
    movz x6, #0x1106
    movz x7, #0x1107
    movz x9, #0x1109
    movz x10, #0x110a
    movz x11, #0x110b
    movz x12, #0x110c
    movz x13, #0x110d
    movz x14, #0x110e
    movz x15, #0x110f
    movz x18, #0x1112
    movz x19, #0x1113
    movz x20, #0x1114
    movz x21, #0x1115
    movz x22, #0x1116
    movz x24, #0x1118
    movz x25, #0x1119
    movz x26, #0x111a
    movz x27, #0x111b
    movz x28, #0x111c
    movi v0.16b, #0x40
    movi v1.16b, #0x41
    movi v2.16b, #0x42
    movi v3.16b, #0x43
    movi v4.16b, #0x44
    movi v5.16b, #0x45
    movi v6.16b, #0x46
    movi v7.16b, #0x47
    movi v8.16b, #0x48
    movi v9.16b, #0x49
    movi v10.16b, #0x4a
    movi v11.16b, #0x4b
    movi v12.16b, #0x4c
    movi v13.16b, #0x4d
    movi v14.16b, #0x4e
    movi v15.16b, #0x4f
    movi v16.16b, #0x50
    movi v17.16b, #0x51
    movi v18.16b, #0x52
    movi v19.16b, #0x53
    movi v20.16b, #0x54
    movi v21.16b, #0x55
    movi v22.16b, #0x56
    movi v23.16b, #0x57
    movi v24.16b, #0x58
    movi v25.16b, #0x59
    movi v26.16b, #0x5a
    movi v27.16b, #0x5b
    movi v28.16b, #0x5c
    movi v29.16b, #0x5d
    movi v30.16b, #0x5e
    movi v31.16b, #0x5f
    movz x0, #0xa000, lsl #16
    msr nzcv, x0
    movz x0, #0x1100
.endm
.macro PROBE_SAVE
    adrp x16, probe_saved
    add x16, x16, :lo12:probe_saved
    stp x19, x20, [x16, #0]
    stp x21, x22, [x16, #16]
    stp x23, x24, [x16, #32]
    stp x25, x26, [x16, #48]
    stp x27, x28, [x16, #64]
    stp x29, x30, [x16, #80]
    stp d8, d9, [x16, #96]
    stp d10, d11, [x16, #112]
    stp d12, d13, [x16, #128]
    stp d14, d15, [x16, #144]
.endm
.macro PROBE_DUMP
    adrp x16, probe_output
    ldr x16, [x16, :lo12:probe_output]
    stp x0, x1, [x16, #0]
    stp x2, x3, [x16, #16]
    stp x4, x5, [x16, #32]
    stp x6, x7, [x16, #48]
    stp x8, x9, [x16, #64]
    stp x10, x11, [x16, #80]
    stp x12, x13, [x16, #96]
    stp x14, x15, [x16, #112]
    str xzr, [x16, #128]
    str xzr, [x16, #136]
    stp x18, x19, [x16, #144]
    stp x20, x21, [x16, #160]
    stp x22, x23, [x16, #176]
    stp x24, x25, [x16, #192]
    stp x26, x27, [x16, #208]
    str x28, [x16, #224]
    add x17, x16, #232
    str q0, [x17], #16
    str q1, [x17], #16
    str q2, [x17], #16
    str q3, [x17], #16
    str q4, [x17], #16
    str q5, [x17], #16
    str q6, [x17], #16
    str q7, [x17], #16
    str q8, [x17], #16
    str q9, [x17], #16
    str q10, [x17], #16
    str q11, [x17], #16
    str q12, [x17], #16
    str q13, [x17], #16
    str q14, [x17], #16
    str q15, [x17], #16
    str q16, [x17], #16
    str q17, [x17], #16
    str q18, [x17], #16
    str q19, [x17], #16
    str q20, [x17], #16
    str q21, [x17], #16
    str q22, [x17], #16
    str q23, [x17], #16
    str q24, [x17], #16
    str q25, [x17], #16
    str q26, [x17], #16
    str q27, [x17], #16
    str q28, [x17], #16
    str q29, [x17], #16
    str q30, [x17], #16
    str q31, [x17], #16
    mrs x0, nzcv
    str x0, [x17]
    adrp x16, probe_saved
    add x16, x16, :lo12:probe_saved
    ldp x19, x20, [x16, #0]
    ldp x21, x22, [x16, #16]
    ldp x23, x24, [x16, #32]
    ldp x25, x26, [x16, #48]
    ldp x27, x28, [x16, #64]
    ldp x29, x30, [x16, #80]
    ldp d8, d9, [x16, #96]
    ldp d10, d11, [x16, #112]
    ldp d12, d13, [x16, #128]
    ldp d14, d15, [x16, #144]
    ret
.endm
.global probe_load
.type probe_load, %function
probe_load:
    PROBE_SAVE
    mov x23, x0
    movz x8, #0x1108
    PROBE_FILL
    stp x16, x17, [sp, #-16]!
    b dave_gc_load_trampoline
.global probe_load_return
probe_load_return:
    ldp x16, x17, [sp], #16
    PROBE_DUMP
.global probe_scan
.type probe_scan, %function
probe_scan:
    PROBE_SAVE
    mov x23, x0
    movz x8, #0x1108
    PROBE_FILL
    stp x16, x17, [sp, #-16]!
    b dave_gc_scan_trampoline
.global probe_scan_return
probe_scan_return:
    ldp x16, x17, [sp], #16
    PROBE_DUMP
.global probe_descriptor
.type probe_descriptor, %function
probe_descriptor:
    PROBE_SAVE
    mov x8, x0
    movz x23, #0x1117
    PROBE_FILL
    stp x16, x17, [sp, #-16]!
    b dave_gc_descriptor_trampoline
.global probe_descriptor_return
probe_descriptor_return:
    ldp x16, x17, [sp], #16
    PROBE_DUMP
)ARM");

enum Kind { Load, Scan, Descriptor };
static uint64_t probe(Kind kind, uintptr_t address) {
    std::memset(probe_registers, 0, sizeof probe_registers);
    if (kind == Load)
        probe_load(address);
    else if (kind == Scan)
        probe_scan(address);
    else
        probe_descriptor(address);
    const unsigned target = kind == Load ? 10 : kind == Scan ? 24 : 8;
    for (unsigned r = 0; r <= 28; ++r) {
        if (r == target || r == 16 || r == 17)
            continue;
        const uint64_t want = r == 23 && kind != Descriptor ? address : 0x1100 + r;
        if (probe_registers[r] != want) {
            std::fprintf(stderr, "kind=%d x%u=%llx want %llx\n", kind, r, (unsigned long long)probe_registers[r],
                         (unsigned long long)want);
            std::abort();
        }
    }
    for (unsigned v = 0; v < 32; ++v) {
        uint64_t pattern = 0;
        std::memset(&pattern, 0x40 + v, 8);
        assert(probe_registers[29 + 2 * v] == pattern && probe_registers[30 + 2 * v] == pattern);
    }
    assert(probe_registers[29 + 64] == 0xa0000000ULL);
    return probe_registers[target];
}

int main() {
    assert(ColdManagedCodec::initialize());
    constexpr size_t count = 64;
    auto* data = static_cast<uint64_t*>(
        mmap(nullptr, count * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(data != MAP_FAILED);
    std::vector<uintptr_t> addresses;
    for (size_t i = 0; i < count; ++i) {
        addresses.push_back(uintptr_t(data + i * 512));
        for (size_t j = 0; j < 512; ++j)
            data[i * 512 + j] = expected(i, j);
    }
    assert(Store::install(addresses.data(), count, eligible));
    Collector::configure(previous, original_restore);
    for (size_t i = 0; i < count / 2; ++i)
        assert(Store::compress(i));
    CollectorLoadHooks::read_cached = Collector::read_word;
    dave_gc_load_return = uintptr_t(&probe_load_return);
    dave_gc_scan_return = uintptr_t(&probe_scan_return);
    dave_gc_descriptor_return = uintptr_t(&probe_descriptor_return);

    // Unconfigured: every read takes the C++ path, which leaves compressed pages compressed only
    // while collecting; outside a collection plain loads restore through the fault handler.
    assert(probe(Load, uintptr_t(data + 40 * 512 + 3)) == expected(40, 3));
    Collector::configure_fast_path();
    assert(dave_gc_fast.hits == 0);

    Collector::event(0);
    const auto compressed = uintptr_t(data + 5 * 512 + 7);
    assert(Store::pages[5].state.load() == 1);
    // A first read publishes the decoded page; repeated reads of that page hit the fast path.
    assert(probe(Load, compressed) == expected(5, 7));
    const auto first = dave_gc_fast.hits;
    for (Kind kind : {Load, Scan, Descriptor})
        for (size_t word : {0, 7, 300, 511})
            assert(probe(kind, uintptr_t(data + 5 * 512 + word)) == expected(5, word));
    assert(dave_gc_fast.hits == first + 12);
    assert(Store::pages[5].state.load() == 1);
    // Another compressed page misses the snapshot until its first slow read.
    const auto misses = dave_gc_fast.hits;
    assert(probe(Scan, uintptr_t(data + 9 * 512 + 1)) == expected(9, 1));
    assert(dave_gc_fast.hits == misses);
    assert(probe(Descriptor, uintptr_t(data + 9 * 512 + 2)) == expected(9, 2));
    assert(dave_gc_fast.hits == misses + 1);
    // Uncompressed pages and unaligned words never come from the snapshot; a word outside every
    // compressed page set loads directly.
    const auto direct = dave_gc_fast.direct;
    const auto outside = static_cast<uint64_t*>(
        mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    outside[3] = 0x1234;
    assert(probe(Scan, uintptr_t(outside + 3)) == 0x1234);
    assert(dave_gc_fast.direct == direct + 1);
    // Inside the store range a never-compressed page loads directly unless its hint bucket is shared.
    assert(probe(Load, uintptr_t(data + 50 * 512 + 9)) == expected(50, 9));
    assert(dave_gc_fast.direct == direct + 1 + !Store::compressed_hints.possible(uintptr_t(data + 50 * 512)));
    const auto unaligned = reinterpret_cast<uintptr_t>(data + 5 * 512 + 8) + 4;
    uint64_t want;
    std::memcpy(&want, reinterpret_cast<const char*>(data + 50 * 512 + 8) + 4, 8);
    assert(probe(Load, unaligned - 5 * 4096 + 50 * 4096) == want);
    // A structural change invalidates every snapshot entry.
    const auto before = dave_gc_fast.hits;
    { Store::Guard lock; }
    assert(probe(Load, compressed) == expected(5, 7));
    assert(dave_gc_fast.hits == before);
    assert(probe(Load, compressed) == expected(5, 7));
    assert(dave_gc_fast.hits == before + 1);
    Collector::event(4);
    // Outside a collection the trampolines load directly; the page fault restores the page.
    const auto plain = dave_gc_fast.hits;
    assert(probe(Load, uintptr_t(data + 6 * 512 + 4)) == expected(6, 4));
    assert(dave_gc_fast.hits == plain);
    assert(Store::pages[6].state.load() == 0);
    std::puts("PASS collector fast loads: snapshot hits, misses, invalidation, plain loads, registers and flags preserved");
}
