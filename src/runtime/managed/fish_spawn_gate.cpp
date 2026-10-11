#include "fish_spawn_gate.h"
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>

extern "C" {
uintptr_t dave_fish_spawn_resume;
uintptr_t dave_fish_spawn_default;
uintptr_t dave_fish_spawn_random;
uintptr_t dave_fish_spawn_yield;
}

extern "C" bool dave_install_fish_spawn_gate(uintptr_t base) {
    if (!base || base % 4 || base > UINTPTR_MAX - 0x7353160)
        return false;
    // Android 1.0.41: replace only the allocator-kind branch in MoveNext.
    const uint32_t expected[] = {0xb9402268, 0x7100051f, 0x54000820, 0x34000a08};
    const auto address = base + 0x7353014;
    if (std::memcmp(reinterpret_cast<void*>(address), expected, sizeof expected))
        return false;
    const auto page_size = size_t(sysconf(_SC_PAGESIZE));
    if (!page_size || (page_size & (page_size - 1)))
        return false;
    const auto page = address & ~(page_size - 1);
    const auto span = ((address + sizeof expected + page_size - 1) & ~(page_size - 1)) - page;
    if (mprotect(reinterpret_cast<void*>(page), span, PROT_READ | PROT_WRITE))
        return false;
    dave_fish_spawn_resume = base + 0x7353024;
    dave_fish_spawn_random = base + 0x7353120;
    dave_fish_spawn_default = base + 0x7353160;
    dave_fish_spawn_yield = base + 0x7352ff0;
    const uint32_t jump[] = {0x58000050, 0xd61f0200};
    const auto target = reinterpret_cast<uintptr_t>(dave_fish_spawn_gate);
    std::memcpy(reinterpret_cast<void*>(address), jump, sizeof jump);
    std::memcpy(reinterpret_cast<void*>(address + 8), &target, sizeof target);
    __builtin___clear_cache(reinterpret_cast<char*>(address), reinterpret_cast<char*>(address + sizeof expected));
    if (mprotect(reinterpret_cast<void*>(page), span, PROT_READ | PROT_EXEC))
        _exit(91);
    return true;
}

// The original coroutine keeps the allocator in x19 and the iterator in x20.
asm(R"ASM(
.text
.p2align 2
.global dave_fish_spawn_gate
.hidden dave_fish_spawn_gate
.type dave_fish_spawn_gate,%function
dave_fish_spawn_gate:
.cfi_startproc
sub sp, sp, #784
.cfi_def_cfa_offset 784
stp x0, x1, [sp, #0]
stp x2, x3, [sp, #16]
stp x4, x5, [sp, #32]
stp x6, x7, [sp, #48]
stp x8, x9, [sp, #64]
stp x10, x11, [sp, #80]
stp x12, x13, [sp, #96]
stp x14, x15, [sp, #112]
stp x16, x17, [sp, #128]
stp x18, x19, [sp, #144]
stp x20, x21, [sp, #160]
stp x22, x23, [sp, #176]
stp x24, x25, [sp, #192]
stp x26, x27, [sp, #208]
stp x28, x29, [sp, #224]
str x30, [sp, #240]
.cfi_offset 30, -544
stp q0, q1, [sp, #256]
stp q2, q3, [sp, #288]
stp q4, q5, [sp, #320]
stp q6, q7, [sp, #352]
stp q8, q9, [sp, #384]
stp q10, q11, [sp, #416]
stp q12, q13, [sp, #448]
stp q14, q15, [sp, #480]
stp q16, q17, [sp, #512]
stp q18, q19, [sp, #544]
stp q20, q21, [sp, #576]
stp q22, q23, [sp, #608]
stp q24, q25, [sp, #640]
stp q26, q27, [sp, #672]
stp q28, q29, [sp, #704]
stp q30, q31, [sp, #736]
mov x0, x19
mov x1, x20
bl dave_fish_spawn_ready
str w0, [sp, #768]
ldp q0, q1, [sp, #256]
ldp q2, q3, [sp, #288]
ldp q4, q5, [sp, #320]
ldp q6, q7, [sp, #352]
ldp q8, q9, [sp, #384]
ldp q10, q11, [sp, #416]
ldp q12, q13, [sp, #448]
ldp q14, q15, [sp, #480]
ldp q16, q17, [sp, #512]
ldp q18, q19, [sp, #544]
ldp q20, q21, [sp, #576]
ldp q22, q23, [sp, #608]
ldp q24, q25, [sp, #640]
ldp q26, q27, [sp, #672]
ldp q28, q29, [sp, #704]
ldp q30, q31, [sp, #736]
ldp x0, x1, [sp, #0]
ldp x2, x3, [sp, #16]
ldp x4, x5, [sp, #32]
ldp x6, x7, [sp, #48]
ldp x8, x9, [sp, #64]
ldp x10, x11, [sp, #80]
ldp x12, x13, [sp, #96]
ldp x14, x15, [sp, #112]
ldp x16, x17, [sp, #128]
ldp x18, x19, [sp, #144]
ldp x20, x21, [sp, #160]
ldp x22, x23, [sp, #176]
ldp x24, x25, [sp, #192]
ldp x26, x27, [sp, #208]
ldp x28, x29, [sp, #224]
ldr x30, [sp, #240]
.cfi_restore 30
ldr w16, [sp, #768]
add sp, sp, #784
.cfi_def_cfa_offset 0
cbz w16, 3f
ldr w8, [x19, #32]
cmp w8, #1
b.eq 1f
cbz w8, 2f
adrp x16, dave_fish_spawn_resume
ldr x16, [x16, :lo12:dave_fish_spawn_resume]
br x16
1:
adrp x16, dave_fish_spawn_random
ldr x16, [x16, :lo12:dave_fish_spawn_random]
br x16
2:
adrp x16, dave_fish_spawn_default
ldr x16, [x16, :lo12:dave_fish_spawn_default]
br x16
3:
adrp x16, dave_fish_spawn_yield
ldr x16, [x16, :lo12:dave_fish_spawn_yield]
br x16
.cfi_endproc
.size dave_fish_spawn_gate, .-dave_fish_spawn_gate
)ASM");
