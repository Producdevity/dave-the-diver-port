#pragma once
#include "../collector_cache.h"
#include <cstring>

namespace ManagedHeap {
struct CollectorHook : CollectorCache::Gate {
    static bool code_matches(uintptr_t module) {
        if (!module)
            return false;
        // Android 1.0.35: callbacks must bracket stopping and reclaiming the original heap.
        const uint32_t before[] = {0xf944b2e8, 0xb4000068, 0x528000c0, 0xd63f0100, 0x940002bf};
        const uint32_t after[] = {0xf944b2e8, 0xb4000068, 0x52800080, 0xd63f0100};
        if (std::memcmp(reinterpret_cast<void*>(module + 0x55d85a8), before, sizeof before) ||
            std::memcmp(reinterpret_cast<void*>(module + 0x55d8a68), after, sizeof after))
            return false;
        return true;
    }
    static bool install(uintptr_t module, Restore restore_pages) {
        if (!restore_pages || !code_matches(module))
            return false;
        auto slot = reinterpret_cast<Callback*>(module + 0xd13a960);
        if (*slot == event)
            return false;
        configure(*slot, restore_pages);
        *slot = event;
        return true;
    }
};
} // namespace ManagedHeap
