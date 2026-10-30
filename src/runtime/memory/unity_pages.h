#pragma once
// Instantiates the shared compressed page store for Unity's DynamicHeapAllocator pools,
// so it reuses the store's SIGSEGV restore path and Unity's ABI offsets stay together.
#include "../compressed_pages.h"
#include "../managed/api.h"
#include "../../../third_party/lz4/lz4.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <vector>

namespace UnityPages {
struct Codec {
    static int compress(const char* source, char* target, int size, int capacity, bool, unsigned char& codec) {
        codec = 0;
        return size == 4096 ? LZ4_compress_default(source, target, size, capacity) : -1;
    }
    static unsigned char strongest() { return 0; }
    static int decode(const char* source, char* target, int size, int capacity, unsigned char codec) {
        return codec || capacity != 4096 ? -1 : LZ4_decompress_safe(source, target, size, capacity);
    }
};
using Store = CompressedPages::Store<Codec, CompressedPages::NoRestoreScope, 131072>;

struct Pool {
    uintptr_t start, end;
};
inline uintptr_t base;
// Append-only so memory operations on other threads can test ranges without a lock.
inline Pool pools[64];
inline std::atomic<size_t> pool_count{0};
inline uint64_t next_discovery_ns;
inline size_t mappings;
// Each restored page is its own mapping; stay well below the kernel's 65530 map limit.
constexpr size_t mapping_limit = 48000;
inline size_t cursor;
inline uint64_t reported_ns;

// Pool headers are read through /proc/self/mem during discovery, so they stay uncompressed.
inline bool eligible(uintptr_t page) {
    for (size_t i = 0, n = pool_count.load(std::memory_order_acquire); i < n; ++i)
        if (page >= pools[i].start && page < pools[i].end)
            return page != pools[i].start;
    return false;
}

inline bool fetch(int fd, uintptr_t address, void* out, size_t size) {
    return address >= 0x1000000 && pread(fd, out, size, off_t(address)) == ssize_t(size);
}

inline bool install(uintptr_t unity) {
    auto vtable = reinterpret_cast<const uintptr_t*>(unity + 0x17a3ed0);
    if (vtable[2] != unity + 0x675a60 || vtable[4] != unity + 0x677c3c)
        return false;
    base = unity;
    return true;
}

// Unity's allocator registry: DynamicHeapAllocator pools are 256 MiB reservations listed at +0x108.
inline size_t read_pools(Pool* out, size_t limit) {
    const int fd = open("/proc/self/mem", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    size_t found = 0;
    uintptr_t manager = 0, allocators[2048];
    if (fetch(fd, base + 0x181a848, &manager, 8) && fetch(fd, manager + 0xa1a0, allocators, sizeof allocators))
        for (size_t i = 0; i < 2048 && found < limit; ++i) {
            const auto allocator = allocators[i];
            uintptr_t head[3];
            if (allocator < 0x1000000 || (allocator & 7) || !fetch(fd, allocator, head, 8) || head[0] != base + 0x17a3ed0 ||
                !fetch(fd, allocator + 0x108, head + 1, 16))
                continue;
            const auto sentinel = allocator + 0x108;
            auto node = head[2];
            for (unsigned n = 0; node != sentinel && n < 64 && found < limit; ++n) {
                uintptr_t next = 0, bytes = 0;
                if (!fetch(fd, node + 8, &next, 8) || !fetch(fd, node + 0x50, &bytes, 8) || (node & 4095) || bytes < 4096 ||
                    bytes > (1u << 30) || (bytes & 4095))
                    break;
                bool known = false;
                for (size_t j = 0; j < found; ++j)
                    known |= out[j].start == node;
                if (!known)
                    out[found++] = {node, node + bytes};
                node = next;
            }
        }
    close(fd);
    std::sort(out, out + found, [](const Pool& a, const Pool& b) { return a.start < b.start; });
    return found;
}

inline std::vector<uintptr_t> resident_pages() {
    std::vector<uintptr_t> pages;
    auto maps = std::fopen("/proc/self/maps", "r");
    if (!maps)
        return pages;
    char line[512], permissions[5];
    unsigned long first, last;
    std::vector<unsigned char> residency;
    mappings = 0;
    while (std::fgets(line, sizeof line, maps)) {
        ++mappings;
        if (std::sscanf(line, "%lx-%lx %4s", &first, &last, permissions) != 3 || permissions[0] != 'r' || permissions[1] != 'w')
            continue;
        for (size_t i = 0, n = pool_count.load(std::memory_order_acquire); i < n; ++i) {
            const auto begin = std::max<uintptr_t>(first, pools[i].start + 4096), end = std::min<uintptr_t>(last, pools[i].end);
            if (begin >= end)
                continue;
            residency.resize((end - begin) / 4096);
            if (syscall(SYS_mincore, reinterpret_cast<void*>(begin), end - begin, residency.data()))
                continue;
            for (size_t p = 0; p < residency.size(); ++p)
                if (residency[p] & 1)
                    pages.push_back(begin + p * 4096);
        }
    }
    std::fclose(maps);
    std::sort(pages.begin(), pages.end());
    return pages;
}

inline void discover(uint64_t now) {
    Pool found[64];
    const auto count = read_pools(found, 64);
    if (!count)
        return;
    for (size_t i = 0; i < count; ++i) {
        const auto known = pool_count.load(std::memory_order_relaxed);
        bool present = false;
        for (size_t j = 0; j < known; ++j)
            present |= pools[j].start == found[i].start && pools[j].end == found[i].end;
        if (!present && known < 64) {
            pools[known] = found[i];
            pool_count.store(known + 1, std::memory_order_release);
        }
    }
    const auto pages = resident_pages();
    if (pages.empty())
        return;
    // Freshly discovered pages wait a full cold interval before their first compression.
    size_t added = 0;
    if (!Store::active.load(std::memory_order_acquire)) {
        const auto take = std::min(pages.size(), Store::page_limit);
        if (!Store::install(pages.data(), take, eligible, now))
            Managed::fail("Unity page store installation");
        Store::configure_refault_policy(true);
        added = take;
    } else if (!Store::extend(pages.data(), std::min(pages.size(), Store::page_limit), added, now))
        return;
    if (added)
        std::fprintf(stderr, "Unity pages pools=%zu tracked=%zu added=%zu\n", pool_count.load(), Store::count, added);
}

// Runs on the cache worker; restores happen in the store's fault handler on the touching thread.
inline void poll(unsigned long available_kib, uint64_t now) {
    constexpr uint64_t second = 1000000000ULL;
    if (!base || available_kib >= 256 * 1024)
        return;
    if (now >= next_discovery_ns) {
        next_discovery_ns = now + 2 * second;
        discover(now);
    }
    if (!Store::active.load(std::memory_order_acquire) || available_kib >= 192 * 1024 || mappings > mapping_limit)
        return;
    const auto started = Store::monotonic_ns();
    for (size_t n = 0; n < 128 && Store::monotonic_ns() - started < 2000000; ++n) {
        size_t index;
        {
            Store::Guard lock;
            if (cursor >= Store::count)
                cursor = 0;
            index = cursor++;
        }
        Store::compress(index, 20 * second);
    }
    if (now >= reported_ns) {
        reported_ns = now + 10 * second;
        std::fprintf(stderr, "Unity pages tracked=%zu saving_kib=%zd faults=%llu mappings=%zu\n", Store::count,
                     Store::saving() / 1024, static_cast<unsigned long long>(Store::fault_restores.load()), mappings);
    }
}

inline bool owns(const void* address, size_t length) {
    if (!Store::active.load(std::memory_order_acquire))
        return false;
    const auto begin = reinterpret_cast<uintptr_t>(address), end = begin + length;
    for (size_t i = 0, n = pool_count.load(std::memory_order_acquire); i < n; ++i)
        if (begin < pools[i].end && end > pools[i].start)
            return true;
    return false;
}
} // namespace UnityPages
