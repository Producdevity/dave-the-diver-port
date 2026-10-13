#pragma once
#include <atomic>
#include <cstdint>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace RestorePages {
class Pool {
    std::atomic_flag gate = ATOMIC_FLAG_INIT;
    uintptr_t next = 0, end = 0;

  public:
    void* take() {
        while (gate.test_and_set(std::memory_order_acquire))
            syscall(SYS_sched_yield);
        if (next == end) {
            void* mapping = reinterpret_cast<void*>(syscall(
                SYS_mmap, nullptr, 1024 * 1024, PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
            if (mapping == MAP_FAILED) {
                gate.clear(std::memory_order_release);
                return MAP_FAILED;
            }
            next = reinterpret_cast<uintptr_t>(mapping);
            end = next + 1024 * 1024;
        }
        void* page = reinterpret_cast<void*>(next);
        next += 4096;
        gate.clear(std::memory_order_release);
        return page;
    }
    bool clear() {
        while (gate.test_and_set(std::memory_order_acquire))
            syscall(SYS_sched_yield);
        const bool success = next == end ||
            syscall(SYS_munmap, reinterpret_cast<void*>(next), end - next) == 0;
        if (success)
            next = end = 0;
        gate.clear(std::memory_order_release);
        return success;
    }
};
}
