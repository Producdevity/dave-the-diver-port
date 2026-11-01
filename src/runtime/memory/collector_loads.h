#pragma once
#include <elf.h>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <sys/mman.h>
#include <unistd.h>
#include <atomic>
#include <cstddef>
extern "C" {
// Lock-free snapshot hit path of ReadSnapshot::read() for the collector loads; misses, unaligned
// words and an unconfigured descriptor take the register-preserving C++ path.
struct DaveGcFast {
    const std::atomic<bool>* collecting;
    const std::atomic<uint64_t>* epoch;
    const std::atomic<uint64_t>* published;
    const std::atomic<uint64_t>* table;
    const std::atomic<uint16_t>* sequence;
    const char* base;
    uint64_t stride;
    uint64_t hits;
    // Words that are provably not compressed load directly; anything else takes the C++ path.
    const std::atomic<bool>* store_active;
    const std::atomic<uintptr_t>* store_first;
    const std::atomic<uintptr_t>* store_last;
    const std::atomic<uint32_t>* hints;
    uint64_t hint_mask;
    const std::atomic<bool>* metadata_active;
    char* const* metadata_arena;
    const std::atomic<size_t>* metadata_pages;
    uint64_t direct;
};
__attribute__((visibility("hidden"))) DaveGcFast dave_gc_fast{};
__attribute__((visibility("hidden"))) uintptr_t dave_gc_load_return = 0, dave_gc_scan_return = 0,
                                                dave_gc_descriptor_return = 0,
                                                dave_metadata_compare_return = 0;
__attribute__((visibility("hidden"))) uint64_t dave_gc_read_word(uintptr_t address);
__attribute__((visibility("hidden"))) uint64_t dave_metadata_read_word(uintptr_t address);
void dave_gc_load_trampoline();
void dave_gc_scan_trampoline();
void dave_gc_descriptor_trampoline();
void dave_metadata_compare_trampoline();
}
static_assert(offsetof(DaveGcFast, epoch) == 8 && offsetof(DaveGcFast, table) == 24 &&
              offsetof(DaveGcFast, base) == 40 && offsetof(DaveGcFast, hits) == 56 &&
              offsetof(DaveGcFast, store_active) == 64 && offsetof(DaveGcFast, hint_mask) == 96 &&
              offsetof(DaveGcFast, metadata_pages) == 120 && offsetof(DaveGcFast, direct) == 128);
asm(R"ARM(.text
.macro DAVE_GC_FAST name, address, target, resume
    stp x0, x1, [sp, #-48]!
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    adrp x16, dave_gc_fast
    add x16, x16, :lo12:dave_gc_fast
    ldr x0, [x16, #0]
    cbz x0, .Lslow_\name
    ldarb w0, [x0]
    cbz w0, .Lplain_\name
    and x1, \address, #7
    cbnz x1, .Lslow_\name
    ldr x0, [x16, #8]
    ldar x1, [x0]
    ldr x2, [x16, #16]
    ldar x2, [x2]
    eor x2, x2, x1
    cbnz x2, .Lslow_\name
    lsr x2, \address, #12
    movz x3, #0x7c15
    movk x3, #0x7f4a, lsl #16
    movk x3, #0x79b9, lsl #32
    movk x3, #0x9e37, lsl #48
    mul x3, x2, x3
    lsr x3, x3, #52
    and x3, x3, #4095
    ldr x4, [x16, #24]
    add x4, x4, x3, lsl #3
    ldar x4, [x4]
    eor x3, x2, x4, lsr #28
    cbnz x3, .Lmiss_\name
    ubfx x3, x4, #14, #14
    and x4, x4, #0x3fff
    ldr x2, [x16, #32]
    add x2, x2, x3, lsl #1
    ldarh w5, [x2]
    and x5, x5, #0x3fff
    eor x5, x5, x4
    cbnz x5, .Lmiss_\name
    ldr x5, [x16, #40]
    ldr x17, [x16, #48]
    madd x5, x3, x17, x5
    and x17, \address, #4095
    ldr x17, [x5, x17]
    dmb ishld
    ldr x5, [x0]
    eor x5, x5, x1
    cbnz x5, .Lslow_\name
    ldrh w5, [x2]
    and x5, x5, #0x3fff
    eor x5, x5, x4
    cbnz x5, .Lslow_\name
    ldr x5, [x16, #56]
    add x5, x5, #1
    str x5, [x16, #56]
    b .Lvalue_\name
.Lmiss_\name:
    ldr x0, [x16, #64]
    ldarb w0, [x0]
    cbz w0, .Lmetadata_\name
    and x1, \address, #0xfffffffffffff000
    ldr x0, [x16, #72]
    ldar x2, [x0]
    sub x3, x1, x2
    tbnz x3, #63, .Lmetadata_\name
    ldr x0, [x16, #80]
    ldar x2, [x0]
    sub x3, x2, x1
    tbnz x3, #63, .Lmetadata_\name
    lsr x2, x1, #12
    eor x3, x2, x2, lsr #16
    eor x3, x3, x2, lsr #32
    ldr x4, [x16, #96]
    and x3, x3, x4
    ldr x4, [x16, #88]
    add x4, x4, x3, lsl #2
    ldar w4, [x4]
    cbnz w4, .Lslow_\name
.Lmetadata_\name:
    ldr x0, [x16, #104]
    cbz x0, .Ldirect_\name
    ldarb w0, [x0]
    cbz w0, .Ldirect_\name
    ldr x0, [x16, #112]
    ldr x0, [x0]
    sub x3, \address, x0
    tbnz x3, #63, .Ldirect_\name
    ldr x0, [x16, #120]
    ldar x4, [x0]
    lsl x4, x4, #12
    sub x4, x4, x3
    sub x4, x4, #1
    tbz x4, #63, .Lslow_\name
.Ldirect_\name:
    ldr x5, [x16, #128]
    add x5, x5, #1
    str x5, [x16, #128]
.Lplain_\name:
    ldr x17, [\address]
.Lvalue_\name:
    ldp x4, x5, [sp, #32]
    ldp x2, x3, [sp, #16]
    ldp x0, x1, [sp], #48
    mov \target, x17
    adrp x16, \resume
    ldr x16, [x16, :lo12:\resume]
    br x16
.Lslow_\name:
    ldp x4, x5, [sp, #32]
    ldp x2, x3, [sp, #16]
    ldp x0, x1, [sp], #48
.endm
.global dave_gc_load_trampoline
.hidden dave_gc_load_trampoline
.type dave_gc_load_trampoline, %function
dave_gc_load_trampoline:
DAVE_GC_FAST load, x23, x10, dave_gc_load_return
sub sp, sp, #688
stp x0, x1, [sp, #0]
stp x2, x3, [sp, #16]
stp x4, x5, [sp, #32]
stp x6, x7, [sp, #48]
stp x8, x9, [sp, #64]
stp x10, x11, [sp, #80]
stp x12, x13, [sp, #96]
stp x14, x15, [sp, #112]
stp x16, x17, [sp, #128]
stp x18, x30, [sp, #144]
mrs x9, nzcv
str x9, [sp, #160]
stp q0, q1, [sp, #176]
stp q2, q3, [sp, #208]
stp q4, q5, [sp, #240]
stp q6, q7, [sp, #272]
stp q8, q9, [sp, #304]
stp q10, q11, [sp, #336]
stp q12, q13, [sp, #368]
stp q14, q15, [sp, #400]
stp q16, q17, [sp, #432]
stp q18, q19, [sp, #464]
stp q20, q21, [sp, #496]
stp q22, q23, [sp, #528]
stp q24, q25, [sp, #560]
stp q26, q27, [sp, #592]
stp q28, q29, [sp, #624]
stp q30, q31, [sp, #656]
mov x0, x23
bl dave_gc_read_word
str x0, [sp, #80]
ldp q0, q1, [sp, #176]
ldp q2, q3, [sp, #208]
ldp q4, q5, [sp, #240]
ldp q6, q7, [sp, #272]
ldp q8, q9, [sp, #304]
ldp q10, q11, [sp, #336]
ldp q12, q13, [sp, #368]
ldp q14, q15, [sp, #400]
ldp q16, q17, [sp, #432]
ldp q18, q19, [sp, #464]
ldp q20, q21, [sp, #496]
ldp q22, q23, [sp, #528]
ldp q24, q25, [sp, #560]
ldp q26, q27, [sp, #592]
ldp q28, q29, [sp, #624]
ldp q30, q31, [sp, #656]
ldr x9, [sp, #160]
msr nzcv, x9
ldp x0, x1, [sp, #0]
ldp x2, x3, [sp, #16]
ldp x4, x5, [sp, #32]
ldp x6, x7, [sp, #48]
ldp x8, x9, [sp, #64]
ldp x10, x11, [sp, #80]
ldp x12, x13, [sp, #96]
ldp x14, x15, [sp, #112]
ldp x16, x17, [sp, #128]
ldp x18, x30, [sp, #144]
add sp, sp, #688
adrp x16, dave_gc_load_return
ldr x16, [x16, :lo12:dave_gc_load_return]
br x16
.size dave_gc_load_trampoline, .-dave_gc_load_trampoline
.global dave_metadata_compare_trampoline
.hidden dave_metadata_compare_trampoline
.type dave_metadata_compare_trampoline, %function
dave_metadata_compare_trampoline:
sub sp, sp, #688
stp x0, x1, [sp, #0]
stp x2, x3, [sp, #16]
stp x4, x5, [sp, #32]
stp x6, x7, [sp, #48]
stp x8, x9, [sp, #64]
stp x10, x11, [sp, #80]
stp x12, x13, [sp, #96]
stp x14, x15, [sp, #112]
stp x16, x17, [sp, #128]
stp x18, x30, [sp, #144]
mrs x9, nzcv
str x9, [sp, #160]
stp q0, q1, [sp, #176]
stp q2, q3, [sp, #208]
stp q4, q5, [sp, #240]
stp q6, q7, [sp, #272]
stp q8, q9, [sp, #304]
stp q10, q11, [sp, #336]
stp q12, q13, [sp, #368]
stp q14, q15, [sp, #400]
stp q16, q17, [sp, #432]
stp q18, q19, [sp, #464]
stp q20, q21, [sp, #496]
stp q22, q23, [sp, #528]
stp q24, q25, [sp, #560]
stp q26, q27, [sp, #592]
stp q28, q29, [sp, #624]
stp q30, q31, [sp, #656]
ldr x0, [sp, #72]
bl dave_metadata_read_word
str x0, [sp, #88]
ldp q0, q1, [sp, #176]
ldp q2, q3, [sp, #208]
ldp q4, q5, [sp, #240]
ldp q6, q7, [sp, #272]
ldp q8, q9, [sp, #304]
ldp q10, q11, [sp, #336]
ldp q12, q13, [sp, #368]
ldp q14, q15, [sp, #400]
ldp q16, q17, [sp, #432]
ldp q18, q19, [sp, #464]
ldp q20, q21, [sp, #496]
ldp q22, q23, [sp, #528]
ldp q24, q25, [sp, #560]
ldp q26, q27, [sp, #592]
ldp q28, q29, [sp, #624]
ldp q30, q31, [sp, #656]
ldr x9, [sp, #160]
msr nzcv, x9
ldp x0, x1, [sp, #0]
ldp x2, x3, [sp, #16]
ldp x4, x5, [sp, #32]
ldp x6, x7, [sp, #48]
ldp x8, x9, [sp, #64]
ldp x10, x11, [sp, #80]
ldp x12, x13, [sp, #96]
ldp x14, x15, [sp, #112]
ldp x16, x17, [sp, #128]
ldp x18, x30, [sp, #144]
add sp, sp, #688
adrp x16, dave_metadata_compare_return
ldr x16, [x16, :lo12:dave_metadata_compare_return]
br x16
.size dave_metadata_compare_trampoline, .-dave_metadata_compare_trampoline
.global dave_gc_scan_trampoline
.hidden dave_gc_scan_trampoline
.type dave_gc_scan_trampoline, %function
dave_gc_scan_trampoline:
DAVE_GC_FAST scan, x23, x24, dave_gc_scan_return
sub sp, sp, #688
stp x0, x1, [sp, #0]
stp x2, x3, [sp, #16]
stp x4, x5, [sp, #32]
stp x6, x7, [sp, #48]
stp x8, x9, [sp, #64]
stp x10, x11, [sp, #80]
stp x12, x13, [sp, #96]
stp x14, x15, [sp, #112]
stp x16, x17, [sp, #128]
stp x18, x30, [sp, #144]
mrs x9, nzcv
str x9, [sp, #160]
stp q0, q1, [sp, #176]
stp q2, q3, [sp, #208]
stp q4, q5, [sp, #240]
stp q6, q7, [sp, #272]
stp q8, q9, [sp, #304]
stp q10, q11, [sp, #336]
stp q12, q13, [sp, #368]
stp q14, q15, [sp, #400]
stp q16, q17, [sp, #432]
stp q18, q19, [sp, #464]
stp q20, q21, [sp, #496]
stp q22, q23, [sp, #528]
stp q24, q25, [sp, #560]
stp q26, q27, [sp, #592]
stp q28, q29, [sp, #624]
stp q30, q31, [sp, #656]
mov x0, x23
bl dave_gc_read_word
str x0, [sp, #168]
ldp q0, q1, [sp, #176]
ldp q2, q3, [sp, #208]
ldp q4, q5, [sp, #240]
ldp q6, q7, [sp, #272]
ldp q8, q9, [sp, #304]
ldp q10, q11, [sp, #336]
ldp q12, q13, [sp, #368]
ldp q14, q15, [sp, #400]
ldp q16, q17, [sp, #432]
ldp q18, q19, [sp, #464]
ldp q20, q21, [sp, #496]
ldp q22, q23, [sp, #528]
ldp q24, q25, [sp, #560]
ldp q26, q27, [sp, #592]
ldp q28, q29, [sp, #624]
ldp q30, q31, [sp, #656]
ldr x24, [sp, #168]
ldr x9, [sp, #160]
msr nzcv, x9
ldp x0, x1, [sp, #0]
ldp x2, x3, [sp, #16]
ldp x4, x5, [sp, #32]
ldp x6, x7, [sp, #48]
ldp x8, x9, [sp, #64]
ldp x10, x11, [sp, #80]
ldp x12, x13, [sp, #96]
ldp x14, x15, [sp, #112]
ldp x16, x17, [sp, #128]
ldp x18, x30, [sp, #144]
add sp, sp, #688
adrp x16, dave_gc_scan_return
ldr x16, [x16, :lo12:dave_gc_scan_return]
br x16
.size dave_gc_scan_trampoline, .-dave_gc_scan_trampoline
.global dave_gc_descriptor_trampoline
.hidden dave_gc_descriptor_trampoline
.type dave_gc_descriptor_trampoline, %function
dave_gc_descriptor_trampoline:
DAVE_GC_FAST descriptor, x8, x8, dave_gc_descriptor_return
sub sp, sp, #688
stp x0, x1, [sp, #0]
stp x2, x3, [sp, #16]
stp x4, x5, [sp, #32]
stp x6, x7, [sp, #48]
stp x8, x9, [sp, #64]
stp x10, x11, [sp, #80]
stp x12, x13, [sp, #96]
stp x14, x15, [sp, #112]
stp x16, x17, [sp, #128]
stp x18, x30, [sp, #144]
mrs x9, nzcv
str x9, [sp, #160]
stp q0, q1, [sp, #176]
stp q2, q3, [sp, #208]
stp q4, q5, [sp, #240]
stp q6, q7, [sp, #272]
stp q8, q9, [sp, #304]
stp q10, q11, [sp, #336]
stp q12, q13, [sp, #368]
stp q14, q15, [sp, #400]
stp q16, q17, [sp, #432]
stp q18, q19, [sp, #464]
stp q20, q21, [sp, #496]
stp q22, q23, [sp, #528]
stp q24, q25, [sp, #560]
stp q26, q27, [sp, #592]
stp q28, q29, [sp, #624]
stp q30, q31, [sp, #656]
mov x0, x8
bl dave_gc_read_word
str x0, [sp, #64]
ldp q0, q1, [sp, #176]
ldp q2, q3, [sp, #208]
ldp q4, q5, [sp, #240]
ldp q6, q7, [sp, #272]
ldp q8, q9, [sp, #304]
ldp q10, q11, [sp, #336]
ldp q12, q13, [sp, #368]
ldp q14, q15, [sp, #400]
ldp q16, q17, [sp, #432]
ldp q18, q19, [sp, #464]
ldp q20, q21, [sp, #496]
ldp q22, q23, [sp, #528]
ldp q24, q25, [sp, #560]
ldp q26, q27, [sp, #592]
ldp q28, q29, [sp, #624]
ldp q30, q31, [sp, #656]
ldr x9, [sp, #160]
msr nzcv, x9
ldp x0, x1, [sp, #0]
ldp x2, x3, [sp, #16]
ldp x4, x5, [sp, #32]
ldp x6, x7, [sp, #48]
ldp x8, x9, [sp, #64]
ldp x10, x11, [sp, #80]
ldp x12, x13, [sp, #96]
ldp x14, x15, [sp, #112]
ldp x16, x17, [sp, #128]
ldp x18, x30, [sp, #144]
add sp, sp, #688
adrp x16, dave_gc_descriptor_return
ldr x16, [x16, :lo12:dave_gc_descriptor_return]
br x16
.size dave_gc_descriptor_trampoline, .-dave_gc_descriptor_trampoline
)ARM");
namespace CollectorLoadHooks {
static uint64_t (*read_cached)(uintptr_t);
static uint64_t (*read_comparison)(uintptr_t);
[[noreturn]] static void fail(unsigned line) {
    std::fprintf(stderr, "Collector native load failure line=%u errno=%d\n", line, errno);
    _exit(97);
}
static uint32_t branch(uintptr_t from, uintptr_t to) {
    intptr_t delta = intptr_t(to) - intptr_t(from);
    if ((delta & 3) || delta < -(intptr_t(1) << 27) || delta >= (intptr_t(1) << 27))
        fail(__LINE__);
    return 0x14000000 | (uint32_t(delta / 4) & 0x03ffffff);
}
static void* allocate_near(uintptr_t site) {
    constexpr int64_t step = 2 * 1024 * 1024;
    for (int64_t distance = step; distance < 128 * 1024 * 1024; distance += step)
        for (int sign : {-1, 1}) {
            auto hint = uintptr_t(intptr_t(site) + sign * distance) & ~uintptr_t(4095);
            void* mapped = mmap(reinterpret_cast<void*>(hint), 4096, PROT_READ | PROT_WRITE,
                                MAP_PRIVATE | MAP_ANONYMOUS | 0x100000, -1, 0);
            if (mapped == MAP_FAILED)
                continue;
            intptr_t delta = intptr_t(mapped) - intptr_t(site);
            if (delta > -(intptr_t(1) << 27) + 4096 && delta < (intptr_t(1) << 27) - 4096)
                return mapped;
            if (munmap(mapped, 4096))
                fail(__LINE__);
        }
    fail(__LINE__);
}
static void* reserved_gap(uintptr_t base) {
    const auto* header = reinterpret_cast<const Elf64_Ehdr*>(base);
    if (std::memcmp(header->e_ident, ELFMAG, SELFMAG) || header->e_ident[EI_CLASS] != ELFCLASS64 ||
        header->e_machine != EM_AARCH64 || header->e_phentsize != sizeof(Elf64_Phdr) ||
        header->e_phnum > 32 || header->e_phoff > 4096)
        fail(__LINE__);
    const auto* entries = reinterpret_cast<const Elf64_Phdr*>(base + header->e_phoff);
    bool left = false, right = false;
    for (unsigned i = 0; i < header->e_phnum; ++i) {
        const auto& p = entries[i];
        if (p.p_type != PT_LOAD)
            continue;
        left |= p.p_vaddr == 0 && p.p_memsz == 0x549a7c4 && p.p_flags == PF_R;
        right |= p.p_vaddr == 0x549e7d0 && p.p_flags == (PF_R | PF_X);
    }
    if (!left || !right)
        fail(__LINE__);
    uintptr_t address = base + 0x549b000;
    FILE* maps = std::fopen("/proc/self/maps", "r");
    if (!maps)
        fail(__LINE__);
    char line[512], permissions[5]{};
    unsigned long first, last;
    bool inaccessible = false;
    while (std::fgets(line, sizeof line, maps))
        if (std::sscanf(line, "%lx-%lx %4s", &first, &last, permissions) == 3 && first <= address &&
            last >= address + 4096) {
            inaccessible = std::memcmp(permissions, "---p", 4) == 0;
            break;
        }
    std::fclose(maps);
    if (!inaccessible)
        fail(__LINE__);
    if (mprotect(reinterpret_cast<void*>(address), 4096, PROT_READ | PROT_WRITE))
        fail(__LINE__);
    return reinterpret_cast<void*>(address);
}
static void install(uintptr_t load, uintptr_t scan, uint64_t (*reader)(uintptr_t), void* reserved = nullptr,
                    uintptr_t descriptor = 0, uintptr_t comparison = 0,
                    uint64_t (*comparison_reader)(uintptr_t) = nullptr) {
    if (read_cached || !reader || load % 4 || scan % 4 || scan - load > 4096)
        fail(__LINE__);
    const uint32_t load_word = 0xf94002ea, scan_word = 0xf94002f8;
    if (std::memcmp(reinterpret_cast<void*>(load), &load_word, 4) ||
        std::memcmp(reinterpret_cast<void*>(scan), &scan_word, 4))
        fail(__LINE__);
    if (descriptor && *reinterpret_cast<const uint32_t*>(descriptor) != 0xf9400108)
        fail(__LINE__);
    if (comparison &&
        (!descriptor || !comparison_reader || *reinterpret_cast<const uint32_t*>(comparison) != 0xf940012b))
        fail(__LINE__);
    const unsigned sites = comparison ? 4 : descriptor ? 3 : 2;
    auto* memory = static_cast<uint32_t*>(reserved ? reserved : allocate_near(load));
    read_cached = reader;
    read_comparison = comparison_reader;
    for (unsigned i = 0; i < sites * 16; ++i)
        if (memory[i])
            fail(__LINE__);
    for (unsigned i = 0; i < sites; ++i) {
        uintptr_t site = i == 3 ? comparison : i == 2 ? descriptor : i ? scan : load;
        uintptr_t stub = uintptr_t(memory) + i * 64;
        auto* words = memory + i * 16;
        uint32_t instructions[] = {0xa9bf47f0, 0x58000070, 0xd61f0200, 0xd503201f};
        std::memcpy(words, instructions, 16);
        uintptr_t wrapper = i == 3   ? uintptr_t(&dave_metadata_compare_trampoline)
                            : i == 2 ? uintptr_t(&dave_gc_descriptor_trampoline)
                            : i      ? uintptr_t(&dave_gc_scan_trampoline)
                                     : uintptr_t(&dave_gc_load_trampoline);
        std::memcpy(words + 4, &wrapper, 8);
        words[6] = 0xa8c147f0;
        words[7] = branch(stub + 28, site + 4);
        if (i == 3)
            dave_metadata_compare_return = stub + 24;
        else if (i == 2)
            dave_gc_descriptor_return = stub + 24;
        else if (i)
            dave_gc_scan_return = stub + 24;
        else
            dave_gc_load_return = stub + 24;
    }
    __builtin___clear_cache(reinterpret_cast<char*>(memory), reinterpret_cast<char*>(memory) + sites * 64);
    if (mprotect(memory, 4096, PROT_READ | PROT_EXEC))
        fail(__LINE__);
    for (unsigned i = 0; i < sites; ++i) {
        uintptr_t site = i == 3 ? comparison : i == 2 ? descriptor : i ? scan : load;
        auto page = reinterpret_cast<void*>(site & ~uintptr_t(4095));
        if (mprotect(page, 4096, PROT_READ | PROT_WRITE))
            fail(__LINE__);
        __atomic_store_n(reinterpret_cast<uint32_t*>(site), branch(site, uintptr_t(memory) + i * 64),
                         __ATOMIC_RELEASE);
        __builtin___clear_cache(reinterpret_cast<char*>(site), reinterpret_cast<char*>(site) + 4);
        if (mprotect(page, 4096, PROT_READ | PROT_EXEC))
            fail(__LINE__);
    }
    std::fprintf(stderr,
                 "Collector native loads enabled veneer_pages=1 registers_preserved=1 original_loads=%u\n",
                 sites);
}
}
extern "C" __attribute__((visibility("hidden"))) uint64_t dave_gc_read_word(uintptr_t address) {
    return CollectorLoadHooks::read_cached(address);
}

extern "C" __attribute__((visibility("hidden"))) uint64_t dave_metadata_read_word(uintptr_t address) {
    return CollectorLoadHooks::read_comparison(address);
}
