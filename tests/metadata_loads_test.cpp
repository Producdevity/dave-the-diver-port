#include "../src/runtime/memory/metadata_cache.h"
#include <cstdlib>
#include <cassert>
#include <cstdio>
#include <limits>
#ifdef NDEBUG
#error assertions_required
#endif
extern "C" void* page_codec_test_malloc(size_t) {
    std::abort();
}
extern "C" void* page_codec_test_calloc(size_t, size_t) {
    std::abort();
}
extern "C" void* page_codec_test_realloc(void*, size_t) {
    std::abort();
}
static uint32_t instruction;
static void stop() {}
static void start() {}
static void model() {
    auto page =
        static_cast<char*>(mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(page != MAP_FAILED);
    for (size_t i = 0; i < 4096; ++i)
        page[i] = char(i);
    for (unsigned size = 0; size < 4; ++size)
        for (unsigned base = 0; base < 32; ++base)
            for (unsigned dest = 0; dest < 32; ++dest) {
                instruction = 0x39400000u | (size << 30) | (3u << 10) | (base << 5) | dest;
                ucontext_t context{};
                for (unsigned r = 0; r < 31; ++r)
                    context.uc_mcontext.regs[r] = 0x12340000 + r;
                context.uc_mcontext.pc = uintptr_t(&instruction);
                context.uc_mcontext.sp = 0x12348000;
                context.uc_mcontext.pstate = 0xb0000000;
                if (base == 31)
                    context.uc_mcontext.sp = uintptr_t(page + 64);
                else
                    context.uc_mcontext.regs[base] = uintptr_t(page + 64);
                auto expected = context;
                const auto address = uintptr_t(page + 64) + (3u << size);
                uint64_t value = 0;
                std::memcpy(&value, reinterpret_cast<void*>(address), 1u << size);
                if (dest != 31)
                    expected.uc_mcontext.regs[dest] = value;
                expected.uc_mcontext.pc += 4;
                assert(MetadataLoadEmulator::execute(&context, address, uintptr_t(page), 1, [&](char* out) {
                    std::memcpy(out, page, 4096);
                    return true;
                }));
                assert(!std::memcmp(&context, &expected, sizeof context));
            }
    MetadataLoadEmulator::Load load;
    ucontext_t context{};
    context.uc_mcontext.regs[1] = uintptr_t(page);
    for (uint32_t op :
         {0xf9000020u, 0x3d800020u, 0xf8408c21u, 0xa9400020u, 0xc8dffc20u, 0xf9800020u, 0xb9800020u})
        assert(!MetadataLoadEmulator::identify(op, context, uintptr_t(page), load));
    context.uc_mcontext.regs[1] = UINTPTR_MAX;
    assert(!MetadataLoadEmulator::identify(0xf9400420, context, 0, load));
    context.uc_mcontext.regs[1] = uintptr_t(page + 4093);
    assert(!MetadataLoadEmulator::identify(0xf9400020, context, uintptr_t(page + 4093), load));
    std::puts("PASS 4096 load contexts: x/w/h/b, every source/destination, SP, zero register, alias, "
              "PC/NZCV/other context preserved; unsupported/overflow/cross-page rejected");
}
__attribute__((noinline)) static uint64_t read64(const char* p) {
    uint64_t value;
    asm volatile("ldr %0,[%1]" : "=r"(value) : "r"(p) : "memory");
    return value;
}
__attribute__((noinline)) static uint64_t flags(const char* p) {
    uint64_t value, original, result;
    asm volatile("mrs %0,nzcv\nmov x11,#0xa0000000\nmsr nzcv,x11\nldr %1,[%3]\nmrs %2,nzcv\nmsr nzcv,%0"
                 : "=&r"(original), "=&r"(value), "=&r"(result)
                 : "r"(p)
                 : "x11", "memory", "cc");
    assert(value == UINT64_C(0x7b7b7b7b7b7b7b7b));
    return result;
}

static void extended_model() {
    auto page = static_cast<unsigned char*>(
        mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(page != MAP_FAILED);
    for (unsigned i = 0; i < 4096; ++i)
        page[i] = i * 17 + 3;
    struct Case {
        uint32_t op;
        int offset;
        unsigned bytes, count;
        bool vector;
        int writeback;
        uint64_t index;
    };
    const Case cases[] = {{0xf85f8020, -8, 8, 1, false, 0, 0},
                          {0xb85fc020, -4, 4, 1, false, 0, 0},
                          {0x785fe020, -2, 2, 1, false, 0, 0},
                          {0x385ff020, -1, 1, 1, false, 0, 0},
                          {0xf8408c20, 8, 8, 1, false, 8, 0},
                          {0xf85f8c20, -8, 8, 1, false, -8, 0},
                          {0xf8408420, 0, 8, 1, false, 8, 0},
                          {0xf8626820, 8, 8, 1, false, 0, 8},
                          {0xf8627820, 16, 8, 1, false, 0, 2},
                          {0xf8624820, 8, 8, 1, false, 0, 8},
                          {0xf862d820, -16, 8, 1, false, 0, 0xfffffffe},
                          {0xf862e820, -8, 8, 1, false, 0, uint64_t(-8)},
                          {0xa9410820, 16, 8, 2, false, 0, 0},
                          {0xa9ff0820, -16, 8, 2, false, -16, 0},
                          {0xa8c10820, 0, 8, 2, false, 16, 0},
                          {0x29410820, 8, 4, 2, false, 0, 0},
                          {0x3dc00420, 16, 16, 1, true, 0, 0},
                          {0xfd400420, 8, 8, 1, true, 0, 0},
                          {0xbd400420, 4, 4, 1, true, 0, 0},
                          {0x7d400420, 2, 2, 1, true, 0, 0},
                          {0x3d400420, 1, 1, 1, true, 0, 0},
                          {0xad410820, 32, 16, 2, true, 0, 0},
                          {0xadff0820, -32, 16, 2, true, -32, 0},
                          {0xacc10820, 0, 16, 2, true, 32, 0},
                          {0x6d410820, 16, 8, 2, true, 0, 0},
                          {0x2d410820, 8, 4, 2, true, 0, 0}};
    unsigned n = 0;
    for (const auto& c : cases) {
        instruction = c.op;
        ucontext_t context{};
        std::memset(&context, 0x59, sizeof context);
        context.uc_mcontext.pc = uintptr_t(&instruction);
        context.uc_mcontext.regs[1] = uintptr_t(page + 128);
        context.uc_mcontext.regs[2] = c.index;
        auto* record = reinterpret_cast<unsigned char*>(context.uc_mcontext.__reserved);
        uint32_t magic = 0x46508001, size = 528;
        std::memcpy(record, &magic, 4);
        std::memcpy(record + 4, &size, 4);
        std::memset(record + 528, 0, 8);
        auto expected = context;
        const unsigned dest = c.op & 31, second = (c.op >> 10) & 31;
        const auto address = uintptr_t(page + 128 + c.offset);
        for (unsigned j = 0; j < c.count; ++j) {
            const unsigned r = j ? second : dest;
            if (c.vector) {
                auto* target = MetadataLoadEmulator::vector_register(expected, r);
                assert(target);
                std::memset(target, 0, 16);
                std::memcpy(target, reinterpret_cast<void*>(address + j * c.bytes), c.bytes);
            } else if (r != 31) {
                uint64_t value = 0;
                std::memcpy(&value, reinterpret_cast<void*>(address + j * c.bytes), c.bytes);
                expected.uc_mcontext.regs[r] = value;
            }
        }
        if (c.writeback)
            expected.uc_mcontext.regs[1] = uintptr_t(page + 128 + c.writeback);
        expected.uc_mcontext.pc += 4;
        bool ok = MetadataLoadEmulator::execute(&context, address, uintptr_t(page), 2, [&](char* out) {
            std::memcpy(out, page, 4096);
            return true;
        });
        if (!ok || std::memcmp(&context, &expected, sizeof context)) {
            std::fprintf(stderr, "extended case %u opcode %08x\n", n, c.op);
            std::abort();
        }
        ++n;
    }
    MetadataLoadEmulator::Load load;
    ucontext_t bad{};
    bad.uc_mcontext.regs[1] = uintptr_t(page + 4090);
    assert(!MetadataLoadEmulator::identify(0xa9400820, bad, uintptr_t(page + 4090), load));
    bad.uc_mcontext.regs[1] = 2;
    assert(!MetadataLoadEmulator::identify(0xf85f8020, bad, uintptr_t(page), load));
    bad.uc_mcontext.regs[1] = UINTPTR_MAX - 3;
    assert(!MetadataLoadEmulator::identify(0xf8626820, bad, 0, load));
    instruction = 0x3dc00020;
    bad.uc_mcontext.regs[1] = uintptr_t(page);
    bad.uc_mcontext.pc = uintptr_t(&instruction);
    auto copy = bad;
    assert(!MetadataLoadEmulator::execute(&bad, uintptr_t(page), uintptr_t(page), 2,
                                          [](char*) { return false; }));
    assert(!std::memcmp(&bad, &copy, sizeof bad));
    std::printf("PASS %u extended contexts: signed displacements, register extensions, writeback, "
                "integer/SIMD pairs, full context preservation and malformed context fallback\n",
                n);
}
static void native_extended(char* memory) {
    const auto expected = UINT64_C(0x7b7b7b7b7b7b7b7b);
    auto restored = MetadataCompressedCache::restored.load();
    auto reads = MetadataLoadEmulator::reads.load();
    uint64_t a, b;
    uint32_t w0, w1;
    char* base = memory + 16384 + 64;
    char* updated = base;
    asm volatile("ldur %0,[%1,#-8]" : "=r"(a) : "r"(base) : "memory");
    assert(a == expected);
    asm volatile("ldr %0,[%1],#8" : "=&r"(a), "+r"(updated)::"memory");
    assert(a == expected && updated == base + 8);
    asm volatile("ldr %0,[%1,#-8]!" : "=&r"(a), "+r"(updated)::"memory");
    assert(a == expected && updated == base);
    uint64_t index = 2;
    asm volatile("ldr %0,[%1,%2,lsl #3]" : "=r"(a) : "r"(base), "r"(index) : "memory");
    assert(a == expected);
    int32_t negative = -2;
    asm volatile("ldr %0,[%1,%w2,sxtw #3]" : "=r"(a) : "r"(base), "r"(negative) : "memory");
    assert(a == expected);
    asm volatile("ldp %0,%1,[%2,#8]" : "=&r"(a), "=&r"(b) : "r"(base) : "memory");
    assert(a == expected && b == expected);
    asm volatile("ldp %w0,%w1,[%2]" : "=&r"(w0), "=&r"(w1) : "r"(base) : "memory");
    assert(w0 == 0x7b7b7b7b && w1 == 0x7b7b7b7b);
    asm volatile("ldp %0,%1,[%2],#16" : "=&r"(a), "=&r"(b), "+r"(updated)::"memory");
    assert(a == expected && b == expected && updated == base + 16);
    alignas(16) unsigned char vector[32];
    std::memset(vector, 0, sizeof vector);
    asm volatile("ldp q0,q1,[%0]\nstp q0,q1,[%1]" ::"r"(base), "r"(vector) : "v0", "v1", "memory");
    for (unsigned char v : vector)
        assert(v == 0x7b);
    std::memset(vector, 0xff, sizeof vector);
    asm volatile("ldr d0,[%0]\nstr q0,[%1]" ::"r"(base), "r"(vector) : "v0", "memory");
    for (unsigned i = 0; i < 16; ++i)
        assert(vector[i] == (i < 8 ? 0x7b : 0));
    std::memset(vector, 0xff, sizeof vector);
    asm volatile("ldr s0,[%0]\nstr q0,[%1]" ::"r"(base), "r"(vector) : "v0", "memory");
    for (unsigned i = 0; i < 16; ++i)
        assert(vector[i] == (i < 4 ? 0x7b : 0));
    assert(MetadataCompressedCache::restored == restored && MetadataLoadEmulator::reads == reads + 11);
    std::puts("PASS 11 actual ARM64 extended fault loads without page restoration; S/D upper lanes cleared; "
              "addressing/writeback preserved");
}

int main() {
    assert(MetadataLoadEmulator::initialize(0x1000000, 0x20000000));
    MetadataLoadEmulator::enabled = true;
    model();
    extended_model();
    constexpr size_t length = 256 * 4096;
    auto memory =
        static_cast<char*>(mmap(nullptr, length, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(memory != MAP_FAILED);
    std::memset(memory, 0x7b, length);
    assert(MetadataCompressedCache::install({true, true, true, true}, memory, length, stop, start));
    auto restored = MetadataCompressedCache::restored.load(), reads = MetadataLoadEmulator::reads.load();
    uint32_t b, h, w;
    asm volatile("ldrb %w0,[%1]" : "=r"(b) : "r"(memory) : "memory");
    asm volatile("ldrh %w0,[%1]" : "=r"(h) : "r"(memory + 2) : "memory");
    asm volatile("ldr %w0,[%1]" : "=r"(w) : "r"(memory + 4) : "memory");
    assert(b == 0x7b && h == 0x7b7b && w == 0x7b7b7b7b);
    assert(read64(memory + 3) == UINT64_C(0x7b7b7b7b7b7b7b7b));
    assert(flags(memory + 8) == 0xa0000000);
    assert(MetadataCompressedCache::restored == restored && MetadataLoadEmulator::reads == reads + 5);
    for (unsigned i = 0; i < 1030; ++i)
        assert(read64(memory) == UINT64_C(0x7b7b7b7b7b7b7b7b));
    assert(MetadataCompressedCache::restored == restored + 1);
    auto p = memory + 4096;
    alignas(16) char vector[16];
    reads = MetadataLoadEmulator::reads.load();
    asm volatile("ldr q0,[%0]\nstr q0,[%1]" ::"r"(p), "r"(vector) : "v0", "memory");
    for (char v : vector)
        assert(v == 0x7b);
    assert(MetadataCompressedCache::restored == restored + 1 && MetadataLoadEmulator::reads == reads + 1);
    memory[8192 + 19] = 42;
    assert(memory[8192 + 19] == 42 && memory[8192 + 20] == 0x7b &&
           MetadataCompressedCache::restored == restored + 2);
    assert(read64(memory + 12285) == UINT64_C(0x7b7b7b7b7b7b7b7b));
    native_extended(memory);
    std::puts("PASS actual ARM64 signal loads: exact bytes and NZCV, bounded hot-page restoration, SIMD "
              "exact bytes, store/cross-page fallback");
}
