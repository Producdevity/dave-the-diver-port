#pragma once
#include <atomic>
#include <pthread.h>
#include <signal.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace MetadataCacheLock {
// Declare the world guard before the cache lock: GC callbacks can read metadata.
struct WorldGuard {
    void (*resume)();
    WorldGuard(void (*stop)(), void (*start)()) : resume(start) { stop(); }
    ~WorldGuard() { resume(); }
    WorldGuard(const WorldGuard&) = delete;
    WorldGuard& operator=(const WorldGuard&) = delete;
};

struct PackerGuard {
    std::atomic_flag& gate;
    sigset_t previous_mask;
    explicit PackerGuard(std::atomic_flag& lock) : gate(lock) {
        sigset_t blocked;
        sigfillset(&blocked);
        if (pthread_sigmask(SIG_SETMASK, &blocked, &previous_mask)) _exit(93);
        while (gate.test_and_set(std::memory_order_acquire)) syscall(SYS_sched_yield);
    }
    ~PackerGuard() {
        gate.clear(std::memory_order_release);
        if (pthread_sigmask(SIG_SETMASK, &previous_mask, nullptr)) _exit(93);
    }
    PackerGuard(const PackerGuard&) = delete;
    PackerGuard& operator=(const PackerGuard&) = delete;
};
}
