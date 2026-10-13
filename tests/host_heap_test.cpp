#include "../src/runtime/memory/host_heap.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#ifdef NDEBUG
#error Assertions must remain enabled
#endif

static void pressure_and_cadence() {
    struct Backend {
        size_t unused = 0;
        unsigned queries = 0, releases = 0;
        size_t unused_bytes() { ++queries; return unused; }
        void release_unused() { ++releases; }
    } backend;
    HostHeap::Reclaimer policy(backend);
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::time_point{};
    assert(!policy.poll(192 * 1024, start) && !backend.queries);
    assert(!policy.poll(100 * 1024, start) && backend.queries == 1);
    backend.unused = 12 * 1024 * 1024;
    assert(!policy.poll(100 * 1024, start + std::chrono::seconds(4)));
    assert(policy.poll(100 * 1024, start + std::chrono::seconds(5)));
    assert(backend.releases == 1 && backend.queries == 2);
    assert(!policy.poll(100 * 1024, start + std::chrono::seconds(6)));
    backend.unused = 8 * 1024 * 1024 - 1;
    assert(!policy.poll(100 * 1024, start + std::chrono::seconds(10)));
    backend.unused += 1;
    assert(policy.poll(100 * 1024, start + std::chrono::seconds(15)));
    assert(backend.releases == 2);
    assert(!policy.poll(256 * 1024, start + std::chrono::seconds(20)));
}

static size_t anonymous_kib() {
    auto file = std::fopen("/proc/self/status", "r");
    assert(file);
    size_t value = 0;
    char line[160];
    while (std::fgets(line, sizeof line, file))
        if (std::sscanf(line, "RssAnon: %zu kB", &value) == 1) break;
    std::fclose(file);
    assert(value);
    return value;
}

static void live_allocations_survive_reclamation() {
    constexpr size_t count = 384, bytes = 65536;
    std::vector<unsigned char*> blocks(count);
    for (size_t i = 0; i < count; ++i) {
        blocks[i] = static_cast<unsigned char*>(std::malloc(bytes));
        assert(blocks[i]);
        std::memset(blocks[i], int(i & 255), bytes);
    }
    for (size_t i = 0; i < count; i += 2) {
        std::free(blocks[i]);
        blocks[i] = nullptr;
    }
    std::atomic<unsigned> ready{0};
    std::atomic<bool> finish{false};
    std::thread workers[2];
    for (auto& worker : workers) worker = std::thread([&] {
        auto memory = static_cast<unsigned char*>(std::malloc(bytes));
        assert(memory);
        std::memset(memory, 0xa7, bytes);
        ready.fetch_add(1, std::memory_order_release);
        while (!finish.load(std::memory_order_acquire)) std::this_thread::yield();
        for (size_t i = 0; i < bytes; ++i) assert(memory[i] == 0xa7);
        std::free(memory);
    });
    while (ready.load(std::memory_order_acquire) != 2) std::this_thread::yield();
    HostHeap::Allocator allocator;
    assert(allocator.unused_bytes() >= 8 * 1024 * 1024);
    const auto before = anonymous_kib();
    HostHeap::Reclaimer policy(allocator);
    assert(policy.poll(100 * 1024, std::chrono::steady_clock::now()));
    const auto after = anonymous_kib();
    assert(before >= after + 8 * 1024);
    for (size_t i = 1; i < count; i += 2) {
        for (size_t j = 0; j < bytes; ++j) assert(blocks[i][j] == (i & 255));
        std::free(blocks[i]);
    }
    finish.store(true, std::memory_order_release);
    for (auto& worker : workers) worker.join();
    std::printf("PASS pressure cadence, concurrent live bytes and reclaimed_kib=%zu\n", before - after);
}

int main() {
    pressure_and_cadence();
    live_allocations_survive_reclamation();
}
