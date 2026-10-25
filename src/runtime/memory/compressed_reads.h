#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>

namespace CompressedPages {
class ReadSnapshot {
    static constexpr unsigned words = 512;
    static constexpr uintptr_t mask = words * sizeof(uint64_t) - 1;
    std::atomic<uint64_t> epoch{1}, published{0};
    std::atomic<uintptr_t> line{0};
    std::atomic<uint64_t> values[words]{};

public:
    static_assert(std::atomic<uint64_t>::is_always_lock_free);

    // Every store lock invalidates before accessing mutable state; publication occurs once per lock.
    void invalidate() {
        epoch.fetch_add(1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
    }

    void reset_admission() { line.store(0, std::memory_order_relaxed); }

    bool read(uintptr_t address, uint64_t& value) const {
        if (address & 7)
            return false;
        const auto version = epoch.load(std::memory_order_acquire);
        if (published.load(std::memory_order_acquire) != version ||
            line.load(std::memory_order_relaxed) != (address & ~mask))
            return false;
        const auto result = values[(address & mask) / 8].load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (epoch.load(std::memory_order_relaxed) != version)
            return false;
        value = result;
        return true;
    }

    void publish(uintptr_t address, const char* page) {
        if (address & 7)
            return;
        const auto target = address & ~mask;
        // Isolated descriptor lookups should not copy an entire page.
        if (line.load(std::memory_order_relaxed) != target) {
            line.store(target, std::memory_order_relaxed);
            published.store(0, std::memory_order_release);
            return;
        }
        const auto offset = (address & 4095) & ~mask;
        for (unsigned i = 0; i < words; ++i) {
            uint64_t value;
            std::memcpy(&value, page + offset + i * 8, sizeof value);
            values[i].store(value, std::memory_order_relaxed);
        }
        published.store(epoch.load(std::memory_order_relaxed), std::memory_order_release);
    }

    void clear() {
        published.store(0, std::memory_order_release);
        line.store(0, std::memory_order_relaxed);
        for (auto& value : values)
            value.store(0, std::memory_order_relaxed);
    }
};
} // namespace CompressedPages
