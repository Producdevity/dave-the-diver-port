#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <sys/mman.h>
#include <sys/syscall.h>

namespace ManagedHeap {
// The caller holds the collector lock and owns a range whose contents may be discarded.
template <class Store> struct DiscardFree {
    static bool prepare(uintptr_t address, size_t length) {
        if (!length || address > UINTPTR_MAX - length || address > UINTPTR_MAX - 4095)
            return false;
        const auto end = (address + length) & ~uintptr_t(4095);
        auto cursor = (address + 4095) & ~uintptr_t(4095);
        if (!Store::active.load(std::memory_order_acquire))
            return true;
        while (cursor < end) {
            uintptr_t selected = end;
            {
                typename Store::Guard lock;
                for (size_t i = Store::lower(cursor); i < Store::count && Store::pages[i].address < end; ++i)
                    if (Store::pages[i].state.load(std::memory_order_acquire) == 1) {
                        selected = Store::pages[i].address;
                        break;
                    }
            }
            if (selected == end)
                break;
            if (Store::memory_operation(SYS_madvise, reinterpret_cast<void*>(selected), 4096, MADV_DONTNEED))
                return false;
            cursor = selected + 4096;
        }
        return true;
    }
};
} // namespace ManagedHeap
