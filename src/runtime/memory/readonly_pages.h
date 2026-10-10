#pragma once
#include <sys/mman.h>
#include <unistd.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
namespace ReadonlyPages {
static uint64_t hash(const unsigned char* p, size_t n) {
    uint64_t value = 14695981039346656037ull;
    for (size_t i = 0; i < n; ++i)
        value = (value ^ p[i]) * 1099511628211ull;
    return value;
}
static int retain(void* pointer, size_t length, const char* basename) {
    if (!pointer || !length || length > 8 * 1024 * 1024 || sysconf(_SC_PAGESIZE) != 4096)
        return 0;
    const auto address = reinterpret_cast<uintptr_t>(pointer);
    if (address > UINTPTR_MAX - length - 4095)
        return 0;
    const auto first = address & ~uintptr_t(4095), last = (address + length + 4095) & ~uintptr_t(4095);
    bool allowed = false;
    char line[4608];
    if (auto maps = std::fopen("/proc/self/maps", "r")) {
        while (std::fgets(line, sizeof line, maps)) {
            unsigned long low = 0, high = 0;
            char flags[5]{}, path[4096]{};
            if (std::sscanf(line, "%lx-%lx %4s %*s %*s %*s %4095[^\n]", &low, &high, flags, path) != 4)
                continue;
            const auto name = std::strrchr(path, '/');
            if (low <= first && last <= high && std::strcmp(flags, "r--p") == 0 && name &&
                std::strcmp(name + 1, basename) == 0) {
                allowed = true;
                break;
            }
        }
        std::fclose(maps);
    }
    if (!allowed)
        return 0;
    auto data = reinterpret_cast<unsigned char*>(first);
    const auto span = last - first;
    const auto before = hash(data, span);
    if (mprotect(data, span, PROT_READ | PROT_WRITE))
        return -1;
    for (size_t i = 0; i < span; i += 4096) {
        auto page = reinterpret_cast<volatile unsigned char*>(data + i);
        auto same = *page;
        *page = same;
    }
    const int restored = mprotect(data, span, PROT_READ);
    const auto after = hash(data, span);
    if (restored || before != after)
        return -1;
    return 1;
}
} // namespace ReadonlyPages
