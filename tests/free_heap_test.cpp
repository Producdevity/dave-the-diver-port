#include "../src/runtime/memory/free_heap.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <unistd.h>

struct Heap {
    inline static uintptr_t module, data;
    inline static unsigned char headers[3][48];
    static uint64_t word(uintptr_t address) { uint64_t value; std::memcpy(&value, reinterpret_cast<void*>(address), 8); return value; }
    static uintptr_t header(uintptr_t block, bool forward) {
        assert(!forward);
        for (unsigned i = 0; i < 3; ++i)
            if (block == data + (i + 1) * 4096)
                return uintptr_t(headers[i]);
        return 0;
    }
};
using FreeHeap = ManagedHeap::FreeHeap<Heap>;
static bool stopped;
static unsigned stops, starts, calls;
static void put(uintptr_t address, uint64_t value) { std::memcpy(reinterpret_cast<void*>(address), &value, 8); }
static void stop() { assert(!stopped); stopped = true; ++stops; }
static void start() { assert(stopped); stopped = false; ++starts; }
static void unmap(void* address, size_t bytes) {
    assert(stopped);
    assert(!madvise(address, bytes, MADV_DONTNEED));
    put(Heap::module + 0xdc32e70, Heap::word(Heap::module + 0xdc32e70) + bytes);
    ++calls;
}
static void reset() {
    assert(!stopped);
    calls = 0;
    std::memset(Heap::headers, 0, sizeof Heap::headers);
    put(Heap::module + 0xde45310 + 60 * 8, Heap::data + 4096);
    put(Heap::module + 0xdc32e70, 0);
    for (unsigned i = 0; i < 3; ++i) {
        auto header = uintptr_t(Heap::headers[i]);
        put(header, i < 2 ? Heap::data + (i + 2) * 4096 : 0);
        put(header + 16, Heap::data + 5 * 4096);
        put(header + 32, 4096);
        Heap::headers[i][25] = 4;
    }
    std::memset(reinterpret_cast<void*>(Heap::data), 0x5a, 6 * 4096);
}
int main() {
    assert(sysconf(_SC_PAGESIZE) == 4096);
    auto module = mmap(nullptr, 0xde48000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    auto data = mmap(nullptr, 6 * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(module != MAP_FAILED && data != MAP_FAILED);
    Heap::module = uintptr_t(module); Heap::data = uintptr_t(data);
    put(Heap::module + 0xde456e0, 1); put(Heap::module + 0xde452f8, 4096);
    put(Heap::module + 0xdc32dd0 + 0x864e0, Heap::data);
    put(Heap::module + 0xdc32dd0 + 0x864e8, 6 * 4096);
    reset();
    auto result = FreeHeap::reclaim(Heap::module, stop, start, unmap, 8192);
    assert(result.valid && result.blocks == 2 && result.bytes == 8192 && result.resident_bytes == 8192);
    assert(!stopped && calls == 2 && Heap::word(Heap::module + 0xdc32e70) == 8192);
    assert(Heap::headers[0][25] == 6 && Heap::headers[1][25] == 6 && Heap::headers[2][25] == 4);
    auto bytes = static_cast<unsigned char*>(data);
    for (size_t i = 0; i < 6 * 4096; ++i)
        assert(bytes[i] == (i >= 4096 && i < 3 * 4096 ? 0 : 0x5a));
    result = FreeHeap::reclaim(Heap::module, stop, start, unmap);
    assert(result.valid && result.blocks == 1 && result.bytes == 4096 && calls == 3);
    result = FreeHeap::reclaim(Heap::module, stop, start, unmap);
    assert(result.valid && !result.bytes && calls == 3);
    reset(); Heap::headers[1][25] = 0;
    result = FreeHeap::reclaim(Heap::module, stop, start, unmap);
    assert(!result.valid && !calls && !stopped && bytes[4096] == 0x5a);
    reset(); put(uintptr_t(Heap::headers[2]), Heap::data + 4096);
    result = FreeHeap::reclaim(Heap::module, stop, start, unmap);
    assert(!result.valid && !calls && !stopped);
    reset(); put(uintptr_t(Heap::headers[1]) + 32, 32 * 4096);
    result = FreeHeap::reclaim(Heap::module, stop, start, unmap);
    assert(!result.valid && !calls && !stopped);
    reset(); Heap::headers[1][25] = 6; put(uintptr_t(Heap::headers[1]) + 32, UINT64_MAX);
    result = FreeHeap::reclaim(Heap::module, stop, start, unmap);
    assert(result.valid && calls == 2 && !stopped);
    const auto before = stops;
    result = FreeHeap::reclaim(Heap::module, stop, start, unmap, FreeHeap::max_bytes + 4096);
    assert(!result.valid && stops == before && stops == starts);
    assert(!munmap(module, 0xde48000) && !munmap(data, 6 * 4096));
    std::puts("PASS free heap: bounded whole extents, stale hb_block, native accounting, live boundaries, idempotence and rejected layouts");
}
