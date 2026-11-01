#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace CompressedPages {
// Lock-free cached reads. Entries point at decoded slots and stay valid while neither the store
// epoch (structural changes) nor the slot's sequence (slot reuse or in-place edits) has moved.
template <size_t Slots> class ReadSnapshot {
    static constexpr unsigned entries = 4096;
    // Entries pack the page number (36 bits), the slot (14 bits) and the low 14 bits of its sequence.
    static constexpr uint64_t stamp_mask = 0x3fff;
    static_assert(Slots <= 16384);
    std::atomic<uint64_t> epoch{1}, published{0};
    std::atomic<uint64_t> table[entries]{};
    std::atomic<uint16_t> sequence[Slots]{};
    const char* base{};
    size_t stride{};

    static unsigned bucket(uint64_t page) { return unsigned((page * 0x9E3779B97F4A7C15ULL) >> 52) & (entries - 1); }

public:
    static_assert(std::atomic<uint64_t>::is_always_lock_free && std::atomic<uint16_t>::is_always_lock_free);

    // Every store lock invalidates before accessing mutable state.
    void invalidate() {
        epoch.fetch_add(1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
    }

    // Called with the gate held, before a decoded slot's bytes change.
    void retire(unsigned slot) {
        sequence[slot].fetch_add(1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
    }

    bool read(uintptr_t address, uint64_t& value) const {
        if (address & 7)
            return false;
        const auto version = epoch.load(std::memory_order_acquire);
        if (published.load(std::memory_order_acquire) != version)
            return false;
        const uint64_t page = address >> 12;
        const auto entry = table[bucket(page)].load(std::memory_order_acquire);
        if (entry >> 28 != page)
            return false;
        const unsigned slot = (entry >> 14) & stamp_mask;
        const auto stamp = entry & stamp_mask;
        if ((sequence[slot].load(std::memory_order_acquire) & stamp_mask) != stamp)
            return false;
        const auto result =
            __atomic_load_n(reinterpret_cast<const uint64_t*>(base + slot * stride + (address & 4095)), __ATOMIC_RELAXED);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (epoch.load(std::memory_order_relaxed) != version ||
            (sequence[slot].load(std::memory_order_relaxed) & stamp_mask) != stamp)
            return false;
        value = result;
        return true;
    }

    // Called with the gate held once `slot` holds the current bytes of `address`'s page.
    void publish(uintptr_t address, unsigned slot, const char* first, size_t step) {
        const auto version = epoch.load(std::memory_order_relaxed);
        if (published.load(std::memory_order_relaxed) != version) {
            for (auto& entry : table)
                entry.store(0, std::memory_order_relaxed);
            base = first;
            stride = step;
            published.store(version, std::memory_order_release);
        }
        const uint64_t page = address >> 12;
        table[bucket(page)].store(page << 28 | uint64_t(slot) << 14 | (sequence[slot].load(std::memory_order_relaxed) & stamp_mask),
                                  std::memory_order_release);
    }

    // Addresses read by the collector load trampolines' lock-free hit path, which repeats read().
    struct Layout {
        const std::atomic<uint64_t>* epoch;
        const std::atomic<uint64_t>* published;
        const std::atomic<uint64_t>* table;
        const std::atomic<uint16_t>* sequence;
    };
    static constexpr unsigned table_entries = entries;
    Layout layout() const { return {&epoch, &published, table, sequence}; }

    void clear() {
        published.store(0, std::memory_order_release);
        for (auto& entry : table)
            entry.store(0, std::memory_order_relaxed);
    }
};
} // namespace CompressedPages
