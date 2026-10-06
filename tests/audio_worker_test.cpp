#include "audio_worker.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <stdexcept>

template<class Condition> static void until(Condition condition) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!condition() && std::chrono::steady_clock::now() < end)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    assert(condition());
}

int main() {
    std::atomic<unsigned> callbacks{0}, owners{0}, failures{0}, cleanups{0};
    struct Cleanup {
        std::atomic<unsigned>& count;
        ~Cleanup() { ++count; }
    };
    auto failed = [&](std::exception_ptr error) noexcept {
        assert(error);
        ++failures;
    };
    auto run = [&](std::atomic<bool>& stopping) {
        assert(owners.fetch_add(1) == 0);
        Cleanup cleanup{cleanups};
        while (!stopping.load(std::memory_order_acquire)) {
            ++callbacks;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        assert(owners.fetch_sub(1) == 1);
    };
    {
        AudioWorker worker;
        for (unsigned cycle = 0; cycle < 20; ++cycle) {
            const auto before = callbacks.load();
            worker.start(run, failed);
            until([&] { return callbacks > before; });
            assert(worker.isRunning());
        }
        std::thread first([&] { worker.stop(); });
        std::thread second([&] { worker.stop(); });
        first.join(); second.join();
        assert(!worker.isRunning() && owners == 0 && cleanups == 20);
        const auto stopped = callbacks.load();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        assert(callbacks == stopped);
        worker.start([&](std::atomic<bool>&) {
            Cleanup cleanup{cleanups};
            throw std::runtime_error("output unavailable");
        }, failed);
        until([&] { return !worker.isRunning(); });
        worker.stop();
        assert(failures == 1 && cleanups == 21);
        const auto before = callbacks.load();
        worker.start(run, failed);
        until([&] { return callbacks > before; });
    }
    assert(owners == 0 && cleanups == 22);
    const auto stopped = callbacks.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    assert(callbacks == stopped);
    std::puts("PASS audio restart, concurrent stop, callback lifetime, exception cleanup and destruction");
}
