#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cstddef>
namespace MethodLookupCache {
template <size_t Capacity> struct Table {
    static_assert(Capacity && !(Capacity & (Capacity - 1)));
    struct Entry {
        std::atomic<uintptr_t> klass{0};
        int arguments = 0;
        uint32_t flags = 0;
        char name[64]{};
        void* method = nullptr;
    };
    Entry entries[Capacity];
    static bool eligible(void* klass, const char* name, void** types) {
        return reinterpret_cast<uintptr_t>(klass) > 1 && name && !types && strnlen(name, 64) < 64;
    }
    static size_t hash(void* klass, const char* name, int arguments, uint32_t flags) {
        uint64_t h =
            (reinterpret_cast<uintptr_t>(klass) >> 4) ^ uint32_t(arguments) ^ uint64_t(flags) * 1099511628211ull;
        for (auto s = reinterpret_cast<const unsigned char*>(name); *s; ++s)
            h = (h ^ *s) * 1099511628211ull;
        return h & (Capacity - 1);
    }
    void* find(void* klass, const char* name, int arguments, uint32_t flags, void** types = nullptr) const {
        if (!eligible(klass, name, types))
            return nullptr;
        const auto key = reinterpret_cast<uintptr_t>(klass), start = hash(klass, name, arguments, flags);
        for (size_t i = 0; i < 8 && i < Capacity; ++i) {
            const auto& e = entries[(start + i) & (Capacity - 1)];
            auto present = e.klass.load(std::memory_order_acquire);
            if (present == key && e.arguments == arguments && e.flags == flags && !std::strcmp(e.name, name))
                return e.method;
        }
        return nullptr;
    }
    void store(void* klass, const char* name, int arguments, uint32_t flags, void* method, void** types = nullptr) {
        if (!method || !eligible(klass, name, types))
            return;
        const auto key = reinterpret_cast<uintptr_t>(klass), start = hash(klass, name, arguments, flags);
        for (size_t i = 0; i < 8 && i < Capacity; ++i) {
            auto& e = entries[(start + i) & (Capacity - 1)];
            auto present = e.klass.load(std::memory_order_acquire);
            if (present == key && e.arguments == arguments && e.flags == flags && !std::strcmp(e.name, name))
                return;
            if (!present) {
                uintptr_t empty = 0;
                if (e.klass.compare_exchange_strong(empty, 1, std::memory_order_acq_rel)) {
                    e.arguments = arguments;
                    e.flags = flags;
                    std::strcpy(e.name, name);
                    e.method = method;
                    e.klass.store(key, std::memory_order_release);
                    return;
                }
            }
        }
    }
};
} // namespace MethodLookupCache
