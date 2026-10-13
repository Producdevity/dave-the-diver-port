#include "restore_pages.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#ifdef NDEBUG
#error Assertions must remain enabled
#endif

static size_t mappings(uintptr_t begin, size_t bytes) {
    std::ifstream file("/proc/self/maps");
    std::string line;
    size_t count = 0;
    while (std::getline(file, line)) {
        unsigned long low, high;
        if (std::sscanf(line.c_str(), "%lx-%lx", &low, &high) == 2 &&
            low < begin + bytes && high > begin)
            ++count;
    }
    return count;
}

int main() {
    assert(sysconf(_SC_PAGESIZE) == 4096);
    constexpr size_t count = 4096, bytes = count * 4096;
    auto destination = static_cast<unsigned char*>(
        mmap(nullptr, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(destination != MAP_FAILED);
    RestorePages::Pool pool;
    for (size_t i = 0; i < count; ++i) {
        void* page = pool.take();
        assert(page != MAP_FAILED);
        std::memset(page, int(i % 251), 4096);
        assert(reinterpret_cast<void*>(syscall(SYS_mremap, page, 4096, 4096,
            MREMAP_FIXED | MREMAP_MAYMOVE, destination + i * 4096)) == destination + i * 4096);
    }
    assert(mappings(uintptr_t(destination), bytes) <= 32);
    assert(pool.clear());
    for (size_t i = 0; i < count; ++i)
        for (size_t j = 0; j < 4096; ++j)
            assert(destination[i * 4096 + j] == i % 251);

    std::vector<std::thread> workers;
    for (size_t worker = 0; worker < 4; ++worker)
        workers.emplace_back([&, worker] {
            for (size_t i = worker; i < count; i += 4) {
                void* page = pool.take();
                assert(page != MAP_FAILED);
                std::memset(page, int((i + 1) % 251), 4096);
                assert(reinterpret_cast<void*>(syscall(SYS_mremap, page, 4096, 4096,
                    MREMAP_FIXED | MREMAP_MAYMOVE, destination + i * 4096)) == destination + i * 4096);
            }
        });
    for (auto& worker : workers)
        worker.join();
    assert(pool.clear());
    for (size_t i = 0; i < count; ++i)
        for (size_t j = 0; j < 4096; ++j)
            assert(destination[i * 4096 + j] == (i + 1) % 251);
    void* page = pool.take();
    assert(page != MAP_FAILED);
    unsigned char resident[256];
    assert(mincore(page, sizeof resident * 4096, resident) == 0);
    for (auto state : resident)
        assert(!(state & 1));
    std::memset(page, 0x5b, 4096);
    assert(reinterpret_cast<void*>(syscall(SYS_mremap, page, 4096, 4096,
        MREMAP_FIXED | MREMAP_MAYMOVE, destination)) == destination);
    assert(pool.clear());
    for (size_t i = 0; i < 4096; ++i)
        assert(destination[i] == 0x5b);
    assert(munmap(destination, bytes) == 0);
    std::puts("PASS restored bytes, bounded mappings, reuse and concurrent reservations");
}
