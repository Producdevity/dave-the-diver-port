#pragma once
#include <deque>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <thread>

class MainThreadJobs {
    std::mutex mutex;
    std::deque<std::function<void()>> jobs;
    std::thread::id owner;
public:
    void bind() {
        std::lock_guard<std::mutex> lock(mutex);
        owner = std::this_thread::get_id();
    }
    void invoke(std::function<void()> job) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (std::this_thread::get_id() != owner) {
                jobs.push_back(std::move(job));
                return;
            }
        }
        job();
    }
    void post(std::function<void()> job) {
        std::lock_guard<std::mutex> lock(mutex);
        jobs.push_back(std::move(job));
    }
    void drain() {
        for (;;) {
            std::function<void()> job;
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (owner != std::this_thread::get_id()) throw std::logic_error("Unity jobs drained from wrong thread");
                if (jobs.empty()) return;
                job = std::move(jobs.front());
                jobs.pop_front();
            }
            job();
        }
    }
};
