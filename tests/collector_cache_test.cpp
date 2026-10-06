#include "collector_cache.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

using Gate = CollectorCache::Gate;
static unsigned calls[10];
static size_t restore() {
    assert(!Gate::allowed());
    return 7;
}
static void original(unsigned event) {
    assert(!Gate::allowed());
    ++calls[event];
}
static void gate_cycles() {
    Gate::configure(original, restore);
    assert(Gate::allowed());
    for (unsigned round = 0; round < 1000; ++round) {
        for (unsigned event : {6u, 7u, 1u, 8u, 9u})
            Gate::event(event);
        assert(!Gate::allowed());
        for (unsigned event : {6u, 7u, 1u, 2u, 8u, 9u, 3u})
            Gate::event(event);
        assert(!Gate::allowed());
        Gate::event(4);
        assert(Gate::allowed());
    }
    assert(Gate::completed == 1000 && Gate::stops == 2000 && Gate::restored == 14000);
    assert(calls[6] == 2000 && calls[2] == 1000 && calls[4] == 1000);
}

struct Store {
    struct Page {
        uintptr_t address;
        std::atomic<unsigned> state;
        Page() : address(0), state(0) {}
    };
    struct Guard {};
    inline static std::atomic<bool> active{true};
    inline static Page pages[4096];
    inline static size_t count = 4096, packed = 0;
    static bool compress(size_t index) {
        assert(index % 2 == 0);
        assert(pages[index].state.exchange(1) == 0);
        ++packed;
        return true;
    }
};
static bool typed(uintptr_t address) { return address % 2 == 0; }
static void bounded_repack() {
    using Repack = CollectorCache::Repack<Store>;
    for (size_t i = 0; i < Store::count; ++i)
        Store::pages[i].address = i;
    assert(Repack::poll(0, true, typed).scanned == 0);
    assert(Repack::poll(1, false, typed).scanned == 0);
    for (unsigned generation = 1; generation <= 3; ++generation) {
        size_t total = 0;
        while (true) {
            auto batch = Repack::poll(generation, true, typed);
            assert(batch.scanned <= 256 && batch.compressed <= 32);
            total += batch.compressed;
            assert(Repack::poll(generation, false, typed).scanned == 0);
            if (batch.completed)
                break;
        }
        assert(total == Store::count / 2);
        assert(Repack::poll(generation, true, typed).scanned == 0);
        for (auto &page : Store::pages)
            page.state = 0;
    }
    assert(Store::packed == 3 * Store::count / 2);
    Store::active = false;
    assert(Repack::poll(4, true, typed).scanned == 0);
}
int main() {
    gate_cycles();
    bounded_repack();
    std::puts("PASS collector visibility, aborted marking, incremental completion, original callbacks and bounded recompression");
}
