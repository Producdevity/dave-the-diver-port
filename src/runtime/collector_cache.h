#pragma once
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace CollectorCache {
struct Gate {
    using Callback = void (*)(unsigned);
    using Restore = size_t (*)();
    inline static std::atomic<bool> collecting{false};
    inline static std::atomic<uint64_t> stops{0}, completed{0}, restored{0};
    inline static Callback previous;
    inline static Restore restore;

    // Configure while the original collector's allocator lock is held.
    static void configure(Callback original, Restore restore_pages) {
        previous = original;
        restore = restore_pages;
    }
    static bool allowed() {
        return !collecting.load(std::memory_order_acquire);
    }
    static void event(unsigned value) {
        if (value == 0 || value == 6) {
            collecting.store(true, std::memory_order_release);
            restored += restore();
            if (value == 6)
                ++stops;
        }
        if (previous)
            previous(value);
        // Boehm END is not emitted for incremental collections; RECLAIM_END is.
        if (value == 4) {
            ++completed;
            collecting.store(false, std::memory_order_release);
        }
    }
};

template <class Store> struct Repack {
    inline static uint64_t seen = 0;
    inline static size_t cursor = 0;
    struct Batch {
        size_t scanned = 0, compressed = 0;
        double milliseconds = 0;
        bool completed = false;
    };
    static Batch poll(uint64_t generation, bool allowed, bool (*typed)(uintptr_t)) {
        Batch result;
        if (!generation || !allowed || !Store::active.load())
            return result;
        if (generation != seen) {
            seen = generation;
            cursor = 0;
        }
        if (cursor == Store::count) {
            result.completed = true;
            return result;
        }
        const auto started = std::chrono::steady_clock::now();
        while (cursor < Store::count && result.scanned < 256 && result.compressed < 32) {
            const size_t index = cursor++;
            uintptr_t address;
            bool restored;
            {
                typename Store::Guard lock;
                address = Store::pages[index].address;
                restored = Store::pages[index].state.load() == 0;
            }
            if (restored && typed(address))
                result.compressed += Store::compress(index);
            ++result.scanned;
            if (std::chrono::steady_clock::now() - started >= std::chrono::milliseconds(2))
                break;
        }
        result.completed = cursor == Store::count;
        result.milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        return result;
    }
};
}
