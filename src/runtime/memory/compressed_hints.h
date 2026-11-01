#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace CompressedPages {
constexpr size_t compressed_hint_buckets(size_t pages) {
    size_t count = 1;
    while (count < pages && count < 65536)
        count <<= 1;
    return count;
}
// Writers hold Store's gate; a zero bucket only bypasses cached reads and writes.
template <size_t MaxPages> class CompressedHints {
    std::atomic<uint32_t> counts[compressed_hint_buckets(MaxPages)]{};
public:
    static_assert(MaxPages && MaxPages <= UINT32_MAX);
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    static constexpr size_t bucket_count = compressed_hint_buckets(MaxPages);
    static size_t bucket(uintptr_t address) {
        const auto page = uint64_t(address >> 12);
        return (page ^ (page >> 16) ^ (page >> 32)) & (bucket_count - 1);
    }
    void clear() {
        for (auto& count : counts)
            count.store(0, std::memory_order_relaxed);
    }
    bool possible(uintptr_t address) const {
        return counts[bucket(address)].load(std::memory_order_acquire) != 0;
    }
    bool add(uintptr_t address) {
        auto& count = counts[bucket(address)];
        const auto value = count.load(std::memory_order_relaxed);
        if (value >= MaxPages)
            return false;
        count.store(value + 1, std::memory_order_release);
        return true;
    }
    bool remove(uintptr_t address) {
        auto& count = counts[bucket(address)];
        const auto value = count.load(std::memory_order_relaxed);
        if (!value)
            return false;
        count.store(value - 1, std::memory_order_release);
        return true;
    }
    const std::atomic<uint32_t>* data() const { return counts; }
    size_t count() const {
        size_t total = 0;
        for (const auto& value : counts)
            total += value.load(std::memory_order_relaxed);
        return total;
    }
};
}
