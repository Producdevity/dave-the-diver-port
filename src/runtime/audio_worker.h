#pragma once
#include <atomic>
#include <exception>
#include <mutex>
#include <thread>
#include <type_traits>
#include <utility>

class AudioWorker {
    std::mutex mutex;
    std::thread thread;
    std::atomic<bool> stopping{true}, active{false};

    void stopLocked() {
        stopping.store(true, std::memory_order_release);
        if (thread.joinable()) thread.join();
    }

public:
    ~AudioWorker() { stop(); }

    template<class Work, class Failed>
    void start(Work work, Failed failed) {
        static_assert(std::is_nothrow_invocable_v<Failed&, std::exception_ptr>);
        std::lock_guard<std::mutex> lock(mutex);
        stopLocked();
        stopping.store(false, std::memory_order_release);
        active.store(true, std::memory_order_release);
        try {
            thread = std::thread([this, work = std::move(work), failed = std::move(failed)]() mutable {
                try { work(stopping); }
                catch (...) { failed(std::current_exception()); }
                active.store(false, std::memory_order_release);
            });
        } catch (...) {
            stopping.store(true, std::memory_order_release);
            active.store(false, std::memory_order_release);
            throw;
        }
    }

    void stop() {
        std::lock_guard<std::mutex> lock(mutex);
        stopLocked();
    }

    bool isRunning() const { return active.load(std::memory_order_acquire); }
};
