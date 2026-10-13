#pragma once
#include "../memory_pressure.h"
#include <chrono>
#include <cstddef>
#include <malloc.h>

namespace HostHeap {
struct Allocator {
    size_t unused_bytes() const {
        // PortMaster's glibc 2.17 target predates mallinfo2.
        const auto info = mallinfo();
        return info.arena > 0 && info.fordblks > 0 ? size_t(info.fordblks) : 0;
    }
    void release_unused() const { malloc_trim(0); }
};

template <class Backend = Allocator> class Reclaimer {
    Backend& backend;
    std::chrono::steady_clock::time_point next{};

  public:
    explicit Reclaimer(Backend& value) : backend(value) {}
    bool poll(unsigned long available_kib, std::chrono::steady_clock::time_point now) {
        if (available_kib >= MemoryPressure::loading.enter_kib || now < next)
            return false;
        next = now + std::chrono::seconds(5);
        if (backend.unused_bytes() < 8 * 1024 * 1024)
            return false;
        backend.release_unused();
        return true;
    }
};
}
