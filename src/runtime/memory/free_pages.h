#pragma once
#include "../managed/api.h"
#include <algorithm>
#include <atomic>
#include <ctime>
#include <sys/mman.h>

namespace UnityMemory::FreePages {
static void (*original_insert)(void *, void *);
static size_t page_size;
constexpr size_t minimum_size = 8192;
struct Slot {
    std::atomic<void *> control{nullptr};
    std::atomic<uint64_t> next{0};
};
static Slot controls[256];
static void discard(void *block) {
    const auto flags = reinterpret_cast<size_t *>(block)[1];
    if (!(flags & 1))
        Managed::fail("TLSF free-page state");
    const auto size = flags & ~size_t(3);
    if (size < minimum_size)
        return;
    const auto address = reinterpret_cast<uintptr_t>(block);
    auto begin = (address + 32 + page_size - 1) & ~(page_size - 1);
    auto end = (address + 8 + size) & ~(page_size - 1);
    if (end <= begin)
        return;
    if (madvise(reinterpret_cast<void *>(begin), end - begin, MADV_DONTNEED))
        Managed::fail("TLSF free-page release");
}
static void insert(void *control, void *block) {
    original_insert(control, block);
    size_t at = (reinterpret_cast<uintptr_t>(control) >> 12) % 256;
    Slot *slot = nullptr;
    for (unsigned i = 0; i < 256; i++, at = (at + 1) % 256) {
        auto found = controls[at].control.load(std::memory_order_relaxed);
        if (!found)
            controls[at].control.compare_exchange_strong(found, control, std::memory_order_relaxed);
        if (!found || found == control) {
            slot = &controls[at];
            break;
        }
    }
    if (!slot)
        return;
    timespec clock{};
    clock_gettime(CLOCK_MONOTONIC, &clock);
    uint64_t now = uint64_t(clock.tv_sec) * 1000 + clock.tv_nsec / 1000000;
    if (now < slot->next.load(std::memory_order_relaxed))
        return;
    slot->next.store(now + 1000, std::memory_order_relaxed);
    auto address = static_cast<unsigned char *>(control);
    const unsigned first_class = minimum_size > 255 ? 63u - __builtin_clzll(minimum_size) - 7u : 0u;
    if (first_class >= 25)
        Managed::fail("TLSF free-page geometry");
    unsigned first = *reinterpret_cast<unsigned *>(address + 32) & (~0u << first_class), visited = 0;
    while (first) {
        unsigned fl = __builtin_ctz(first);
        first &= first - 1;
        if (fl >= 25)
            Managed::fail("TLSF free-page geometry");
        unsigned second = reinterpret_cast<unsigned *>(address + 36)[fl];
        while (second) {
            unsigned sl = __builtin_ctz(second);
            second &= second - 1;
            void *node = reinterpret_cast<void **>(address + 0x88)[fl * 32 + sl];
            while (node != control) {
                if (!node || ++visited > 1000000)
                    Managed::fail("TLSF free-page geometry");
                discard(node);
                node = reinterpret_cast<void **>(node)[2];
            }
        }
    }
}
} // namespace UnityMemory::FreePages

namespace UnityMemory::JobPages {
struct Result {
    uint64_t blocks = 0, bytes = 0, resident = 0;
};
static size_t page_size;
static int (*original_choose)(void *, size_t, unsigned *);
static std::atomic<uint64_t> next_sample{0};
static Result discard_free(unsigned char *control) {
    auto lock = __atomic_load_n(reinterpret_cast<unsigned *>(control + 0x7c0), __ATOMIC_ACQUIRE);
    if (lock != 1 && lock != 2)
        Managed::fail("job allocator free-page geometry");
    auto count = *reinterpret_cast<unsigned *>(control + 0x490);
    if (count > 64)
        Managed::fail("job allocator free-page geometry");
    auto free = *reinterpret_cast<uint64_t *>(control + 0x768);
    auto current = __atomic_load_n(reinterpret_cast<uint64_t *>(control + 0x4d8), __ATOMIC_RELAXED) >> 57;
    const size_t page = page_size;
    Result result;
    for (unsigned i = 0; i < count; ++i) {
        if (!(free & (uint64_t(1) << i)) || i == current)
            continue;
        auto address = *reinterpret_cast<uintptr_t *>(control + 0x88 + i * 16);
        auto size = *reinterpret_cast<size_t *>(control + 0x90 + i * 16);
        if (!address || !size)
            continue;
        auto live = __atomic_load_n(reinterpret_cast<int64_t *>(control + 0x518 + i * 8), __ATOMIC_RELAXED);
        if (live || address % page || size % page || size > 64 * 1024 * 1024)
            Managed::fail("job allocator free-page geometry");
        unsigned char pages[16384];
        if (size / page > sizeof pages)
            Managed::fail("job allocator free-page geometry");
        if (mincore(reinterpret_cast<void *>(address), size, pages))
            Managed::fail("job allocator free-page geometry");
        uint64_t resident = 0;
        for (size_t j = 0; j < size / page; ++j)
            if (pages[j] & 1)
                resident += page;
        if (!resident)
            continue;
        if (madvise(reinterpret_cast<void *>(address), size, MADV_DONTNEED))
            Managed::fail("job allocator free-page geometry");
        ++result.blocks;
        result.bytes += size;
        result.resident += resident;
    }
    return result;
}
static int choose(void *self, size_t bytes, unsigned *size_class) {
    timespec stamp{};
    clock_gettime(CLOCK_MONOTONIC, &stamp);
    uint64_t now = uint64_t(stamp.tv_sec) * 1000 + stamp.tv_nsec / 1000000;
    auto next = next_sample.load(std::memory_order_relaxed);
    if (now >= next && next_sample.compare_exchange_strong(next, now + 1000, std::memory_order_relaxed))
        discard_free(static_cast<unsigned char *>(self));
    return original_choose(self, bytes, size_class);
}
} // namespace UnityMemory::JobPages
