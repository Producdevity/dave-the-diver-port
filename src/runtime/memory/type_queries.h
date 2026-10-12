#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <pthread.h>
namespace TypeQueries {
constexpr size_t slots = 65536;
constexpr uintptr_t mask = UINT64_C(0xb69735da80ce124f);
struct Entry {
    uintptr_t first = 0, second = 0;
    unsigned flags = 0;
    bool value = false;
};
struct Shard {
    pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
};
inline Entry entries[slots];
inline Shard shards[64];
inline std::atomic<uint64_t> hits{0}, misses{0}, parameter_reads{0}, checks{0}, mismatches{0};
inline std::atomic<bool> valid{true};
inline bool (*original_subclass)(void*, void*, bool);
inline bool (*active)();
inline bool (*read_word)(uintptr_t, uint64_t&);
inline size_t slot(uintptr_t first, uintptr_t second, bool flag) {
    auto h =
        first ^ (second * UINT64_C(0x9e3779b97f4a7c15)) ^ (uintptr_t(flag) * UINT64_C(0x632be59bd9b4e019));
    h ^= h >> 27;
    h *= UINT64_C(0x94d049bb133111eb);
    return (h >> 32) & (slots - 1);
}
struct Lock {
    pthread_mutex_t* p;
    explicit Lock(size_t at) : p(&shards[at % 64].mutex) {
        pthread_mutex_lock(p);
    }
    ~Lock() {
        pthread_mutex_unlock(p);
    }
};
inline bool subclass(void* first, void* second, bool interfaces) {
    if (!active() || !valid.load(std::memory_order_acquire) || !first || !second)
        return original_subclass(first, second, interfaces);
    const auto a = uintptr_t(first) ^ mask, b = uintptr_t(second) ^ mask;
    const auto at = slot(uintptr_t(first), uintptr_t(second), interfaces);
    bool found = false, cached = false;
    {
        Lock lock(at);
        const auto& e = entries[at];
        if (e.first == a && e.second == b && e.flags == unsigned(interfaces)) {
            found = true;
            cached = e.value;
        }
    }
    if (found) {
        auto n = hits.fetch_add(1);
        if ((n & 255) == 255) {
            ++checks;
            auto original = original_subclass(first, second, interfaces);
            if (original != cached) {
                ++mismatches;
                valid.store(false, std::memory_order_release);
                return original;
            }
        }
        return cached;
    }
    auto result = original_subclass(first, second, interfaces);
    ++misses;
    {
        Lock lock(at);
        entries[at] = {a, b, unsigned(interfaces), result};
    }
    return result;
}
inline unsigned parameters(void* method) {
    const auto address = uintptr_t(method) + 0x52;
    uint64_t value;
    if (read_word(address & ~uintptr_t(7), value)) {
        ++parameter_reads;
        return unsigned((value >> ((address & 7) * 8)) & 255);
    }
    unsigned result;
    asm volatile("ldrb %w0, [%1]" : "=r"(result) : "r"(address) : "memory");
    return result;
}
inline void clear() {
    for (size_t i = 0; i < slots; ++i) {
        Lock lock(i);
        entries[i] = {};
    }
}
}
