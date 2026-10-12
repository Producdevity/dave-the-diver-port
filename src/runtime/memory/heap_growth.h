#pragma once
#include "method_items.h"
#include <algorithm>
#include <atomic>
#include <sys/mman.h>
template <class Store> struct HeapGrowth {
    struct Range {
        uintptr_t address;
        size_t bytes;
    };
    inline static Range* ranges;
    inline static uintptr_t* scratch;
    inline static std::atomic<uint64_t> produced{0}, consumed{0}, registered{0}, compressed{0},
        notifications{0};
    inline static size_t offset = 0;
    inline static unsigned sweep = 0;
    static bool initialize() {
        ranges = static_cast<Range*>(
            mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        scratch = static_cast<uintptr_t*>(mmap(nullptr, Store::page_limit * sizeof(uintptr_t),
                                               PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        return ranges != MAP_FAILED && scratch != MAP_FAILED;
    }
    static bool observe(uintptr_t address, size_t bytes) {
        if (!Store::active.load(std::memory_order_acquire) || !address || (address & 4095) || !bytes ||
            (bytes & 4095) || bytes > 128 * 1024 * 1024 || address > UINTPTR_MAX - bytes)
            return false;
        size_t n;
        {
            typename Store::Guard lock;
            n = Store::count;
            for (size_t i = 0; i < n; ++i)
                scratch[i] = Store::pages[i].address;
        }
        if (bytes / 4096 > Store::page_limit - n)
            return false;
        for (size_t i = 0; i < bytes; i += 4096)
            scratch[n++] = address + i;
        std::sort(scratch, scratch + n);
        n = std::unique(scratch, scratch + n) - scratch;
        size_t added = 0;
        if (!Store::extend(scratch, n, added))
            Store::fail();
        registered.fetch_add(added, std::memory_order_relaxed);
        const auto tail = produced.load(std::memory_order_relaxed);
        if (tail - consumed.load(std::memory_order_acquire) >= 64)
            return false;
        ranges[tail % 64] = {address, bytes};
        produced.store(tail + 1, std::memory_order_release);
        ++notifications;
        return true;
    }
    static size_t poll(size_t limit, uint64_t budget_ns) {
        size_t scanned = 0;
        const auto started = Store::monotonic_ns();
        while (scanned < limit) {
            auto head = consumed.load(std::memory_order_relaxed);
            if (head == produced.load(std::memory_order_acquire))
                break;
            const auto range = ranges[head % 64];
            auto address = range.address + offset;
            compressed.fetch_add(Store::compress_address(address), std::memory_order_relaxed);
            ++scanned;
            offset += 4096;
            if (offset == range.bytes) {
                offset = 0;
                if (++sweep == 8) {
                    sweep = 0;
                    consumed.store(head + 1, std::memory_order_release);
                }
            }
            if (Store::monotonic_ns() - started >= budget_ns)
                break;
        }
        return scanned;
    }
    static bool idle() {
        return consumed.load(std::memory_order_acquire) == produced.load(std::memory_order_acquire);
    }
};
