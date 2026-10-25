#include "../src/runtime/memory/managed_heap.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <sys/mman.h>

struct Store {
    struct Page {
        uintptr_t address;
        std::atomic<unsigned> state;
        Page() : address(0), state(0) {}
    };
    inline static bool insert_on_unlock;
    struct Guard {
        ~Guard() {
            if (!insert_on_unlock)
                return;
            insert_on_unlock = false;
            for (size_t i = count; i; --i) {
                pages[i].address = pages[i - 1].address;
                pages[i].state = pages[i - 1].state.load();
            }
            pages[0].address -= 4096;
            pages[0].state = 0;
            ++count;
        }
    };
    inline static Page pages[128];
    inline static size_t count = 0, compressed = 0, restored = 0, extensions = 0;
    inline static std::atomic<bool> active{false};
    inline static bool deferred_protection = false;
    inline static bool (*eligible)(uintptr_t);
    static constexpr size_t page_limit = 128;
    static size_t lower(uintptr_t address) {
        size_t i = 0;
        while (i < count && pages[i].address < address)
            ++i;
        return i;
    }
    static bool install(const uintptr_t* input, size_t length, bool (*check)(uintptr_t)) {
        assert(!active && length <= page_limit);
        for (size_t i = 0; i < length; ++i)
            pages[i].address = input[i];
        count = length;
        eligible = check;
        active = true;
        return true;
    }
    static bool compress(size_t i) {
        if (pages[i].state || !eligible(pages[i].address))
            return false;
        pages[i].state = 1;
        ++compressed;
        return true;
    }
    static bool compress_address(uintptr_t address) {
        Guard lock;
        const auto index = lower(address);
        assert(index < count && pages[index].address == address);
        return compress(index);
    }
    static void restore(Page& page) {
        assert(page.state.exchange(0) == 1);
        ++restored;
    }
    static bool compact_if_fragmented_locked(size_t minimum) { assert(minimum == 1024 * 1024); return false; }
    static bool extend(const uintptr_t* input, size_t length, size_t& added) {
        ++extensions;
        assert(length >= count && length <= page_limit);
        for (size_t i = 0; i < count; ++i)
            assert(input[i] == pages[i].address);
        added = length - count;
        for (size_t i = count; i < length; ++i)
            pages[i].address = input[i];
        count = length;
        return true;
    }
    [[noreturn]] static void fail() { std::abort(); }
};
using Heap = ManagedHeap::Layout<Store>;
using Collector = ManagedHeap::CollectorHook;
static uintptr_t module;
static bool stopped;
static unsigned stops, starts, original_events;
static void stop() {
    assert(!stopped);
    stopped = true;
    ++stops;
}
static void start() {
    assert(stopped);
    stopped = false;
    ++starts;
}
static void original_event(unsigned) {
    assert(!Collector::allowed());
    ++original_events;
}
static void* lookup(const char* name) {
    if (!std::strcmp(name, "il2cpp_init"))
        return reinterpret_cast<void*>(module + 0x5bd45b4);
    if (!std::strcmp(name, "il2cpp_stop_gc_world"))
        return reinterpret_cast<void*>(stop);
    if (!std::strcmp(name, "il2cpp_start_gc_world"))
        return reinterpret_cast<void*>(start);
    return nullptr;
}
static uintptr_t map(size_t bytes) {
    auto p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(p != MAP_FAILED);
    return reinterpret_cast<uintptr_t>(p);
}
static void put(uintptr_t address, uint64_t value) { std::memcpy(reinterpret_cast<void*>(address), &value, 8); }
int main(int argc, char** argv) {
    const bool excess = argc == 2 && !std::strcmp(argv[1], "excess");
    const bool exact = argc == 2 && !std::strcmp(argv[1], "exact");
    assert(argc == 1 || excess || exact);
    constexpr size_t image_bytes = 0xde46000;
    module = map(image_bytes);
    Heap::base = module;
    assert(!Heap::eligible(1));
    assert(!Collector::code_matches(module));
    const uint32_t before[] = {0xf943c2e8, 0xb4000068, 0x528000c0, 0xd63f0100, 0x940002bf};
    const uint32_t after[] = {0xf943c2e8, 0xb4000068, 0x52800080, 0xd63f0100};
    const uint32_t heap_code[] = {0x39406528, 0xf9401136, 0x37100268};
    std::memcpy(reinterpret_cast<void*>(module + 0x5c3f338), before, sizeof before);
    assert(!Collector::code_matches(module));
    std::memcpy(reinterpret_cast<void*>(module + 0x5c3f7f8), after, sizeof after);
    std::memcpy(reinterpret_cast<void*>(module + 0x5c478e0), heap_code, sizeof heap_code);
    assert(Collector::code_matches(module) && !Collector::install(module, nullptr));
    auto slot = reinterpret_cast<Collector::Callback*>(module + 0xde45780);
    *slot = original_event;
    const size_t heap_pages = excess ? 129 : exact ? 128 : 96;
    auto heap = map(heap_pages * 4096), headers = map(8192);
    auto arrays = module + 0xdc32dd0;
    put(module + 0xde456e0, 1);
    put(arrays + 0x864e0, heap);
    put(arrays + 0x864e8, (excess || exact ? heap_pages : 64) * 4096);
    uintptr_t previous_key = ~uintptr_t(0), node = 0;
    for (size_t i = 0; i < heap_pages; ++i) {
        auto address = heap + i * 4096, key = address >> 22;
        if (key != previous_key) {
            node = map(0x3000);
            put(node + 0x2010, key);
            put(arrays + 0x20e4e0 + (key & 2047) * 8, node);
            previous_key = key;
        }
        auto h = headers + i * 48;
        put(h + 16, address);
        put(h + 32, 4096);
        *reinterpret_cast<unsigned char*>(h + 25) = i < 32 ? 0 : 4;
        if (i == 33) {
            *reinterpret_cast<unsigned char*>(h + 24) = 1;
            *reinterpret_cast<unsigned char*>(h + 25) = 0;
        }
        put(node + ((address >> 12) & 1023) * 8, h);
        assert(Heap::header(address) == h);
        assert(Heap::eligible(address) == (i < 32));
    }
    assert(!Heap::eligible(heap + 1));
    put(module + 0xde456e0, 4097);
    assert(!Heap::eligible(heap));
    put(module + 0xde456e0, 1);
    auto kind = reinterpret_cast<unsigned char*>(headers + 24);
    kind[0] = 3;
    put(headers + 40, uint64_t(-21));
    assert(!Heap::eligible(heap));
    Heap::collector_visible = true;
    assert(Heap::eligible(heap));
    kind[1] = 4;
    assert(!Heap::eligible(heap));
    kind[1] = 0;
    Collector::collecting = true;
    assert(!Heap::eligible(heap) && Heap::eligible(heap + 4096));
    Collector::collecting = false;
    Heap::bridge_ready = true;
    Heap::install(lookup);
    assert(stops == starts && !stopped && Store::count == (excess ? 32 : exact ? 128 : 64) &&
           Store::compressed == 32);
    if (excess || exact) {
        std::puts("PASS initial heap registry capacity and eligible-only fallback");
        return 0;
    }
    assert(!Collector::install(module, Heap::restore_visible));
    (*slot)(6);
    assert(Store::restored == 1 && Store::pages[0].state == 0 && !Collector::allowed());
    (*slot)(4);
    assert(Collector::allowed() && original_events == 2);
    Heap::collector_repack(120);
    assert(Store::pages[0].state == 1);
    const auto before_reuse = stops;
    for (size_t i = 32; i < 64; ++i) {
        *reinterpret_cast<unsigned char*>(headers + i * 48 + 24) = 0;
        *reinterpret_cast<unsigned char*>(headers + i * 48 + 25) = 0;
        assert(Store::compress_address(heap + i * 4096));
    }
    assert(Store::count == 64 && stops == before_reuse);
    put(arrays + 0x864e8, 96 * 4096);
    for (size_t i = 64; i < 96; ++i)
        *reinterpret_cast<unsigned char*>(headers + i * 48 + 25) = 0;
    Heap::grow(lookup, true);
    assert(Store::count == 96 && Heap::Fresh::count == 32 && !Heap::Fresh::idle());
    assert(!Heap::Fresh::schedule(nullptr, 1));
    while (!Heap::Fresh::idle()) {
        auto batch = Heap::Fresh::poll();
        assert(batch.scanned && batch.scanned <= 32 && batch.compressed <= batch.scanned);
    }
    assert(Store::compressed == 97 && Store::restored == 2 && stops == starts);
    assert(Heap::Fresh::schedule(nullptr, 0));
    assert(!Heap::Fresh::schedule(nullptr, 1));
    assert(!Heap::Fresh::schedule(&heap, Store::page_limit + 1));
    Heap::collector_fault_restore = true;
    assert(Heap::restore_visible() == 0);
    Heap::repack();
    const auto count = Store::count;
    auto compressed = Store::compressed;
    Store::restore(Store::pages[1]);
    auto extensions = Store::extensions;
    Heap::grow(lookup);
    assert(Store::extensions == extensions);
    assert(Store::count == count && Store::pages[1].state == 1 && Store::compressed == compressed + 1);
    compressed = Store::compressed;
    Store::restore(Store::pages[2]);
    Heap::grow(lookup, true);
    assert(Store::count == count && Store::pages[2].state == 0 && Store::compressed == compressed);
    assert(Heap::Fresh::idle() && stops == starts && !stopped);
    const auto first = heap + 60 * 4096, header = headers + 60 * 48;
    auto index = Heap::word(arrays + 0x20e4e0 + ((first >> 22) & 2047) * 8);
    put(header + 32, 3 * 4096);
    for (size_t i = 1; i < 3; ++i) {
        const auto address = first + i * 4096;
        auto table = Heap::word(arrays + 0x20e4e0 + ((address >> 22) & 2047) * 8);
        put(table + ((address >> 12) & 1023) * 8, 1);
        assert(Heap::header(address) == header && Heap::eligible(address));
        assert(!Heap::header(address, false));
    }
    assert(Heap::header(first, false) == header);
    put(index + ((first >> 12) & 1023) * 8, 0);
    assert(!Heap::header(first) && !Heap::header(first, false));
    Store::restore(Store::pages[3]);
    const auto selected = Store::pages[3].address;
    assert(Heap::Fresh::schedule(&selected, 1));
    Store::insert_on_unlock = true;
    assert(Heap::Fresh::poll().compressed == 1);
    assert(Store::count == 97 && Store::pages[4].address == selected && Store::pages[4].state == 1);
    std::puts("PASS guarded heap ABI, typed collector visibility, original callbacks, growth and bounded fresh pages");
}
