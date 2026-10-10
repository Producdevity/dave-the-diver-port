#pragma once
#include <cstdint>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>

namespace Arm64Hook {
inline bool supported(uint32_t word) {
    if ((word & 0x9f000000) == 0x90000000 || (word & 0xfc000000) == 0x94000000 ||
        (word & 0x7e000000) == 0x34000000) return true;
    return (word & 0x9f000000) != 0x10000000 && (word & 0x7c000000) != 0x14000000 &&
        (word & 0xff000010) != 0x54000000 && (word & 0x7e000000) != 0x34000000 &&
        (word & 0x7e000000) != 0x36000000 && (word & 0x3b000000) != 0x18000000;
}

inline void* install(uintptr_t address, const uint32_t* expected, void* target) {
    if (!address || address % 4 || !expected || !target || std::memcmp(reinterpret_cast<void*>(address), expected, 16)) return nullptr;
    for (unsigned i = 0; i < 4; ++i) if (!supported(expected[i])) return nullptr;
    const auto page_size = size_t(sysconf(_SC_PAGESIZE));
    if (!page_size || (page_size & (page_size - 1))) return nullptr;
    auto memory = static_cast<uint32_t*>(mmap(nullptr, page_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (memory == MAP_FAILED) return nullptr;
    size_t offsets[4], count = 0;
    for (unsigned i = 0; i < 4; ++i) {
        offsets[i] = count;
        const auto word = expected[i];
        count += (word & 0x9f000000) == 0x90000000 ? 4 :
                 (word & 0xfc000000) == 0x94000000 ? 5 :
                 (word & 0x7e000000) == 0x34000000 ? 6 : 1;
    }
    count = 0;
    auto absolute = [&](unsigned reg, uint64_t value) {
        for (unsigned i = 0; i < 4; ++i) memory[count++] = (i ? 0xf2800000 : 0xd2800000) | (i << 21) | (((value >> (16 * i)) & 65535) << 5) | reg;
    };
    for (unsigned i = 0; i < 4; ++i) {
        const auto word = expected[i];
        if ((word & 0x9f000000) == 0x90000000) {
            int64_t immediate = int64_t(((word >> 5) & 0x7ffff) << 2 | ((word >> 29) & 3));
            if (immediate & (1 << 20)) immediate -= 1 << 21;
            absolute(word & 31, ((address + i * 4) & ~uintptr_t(4095)) + immediate * 4096);
        } else if ((word & 0xfc000000) == 0x94000000) {
            int64_t offset = word & 0x03ffffff;
            if (offset & (1 << 25)) offset -= 1 << 26;
            auto destination = address + i * 4 + offset * 4;
            if (destination >= address && destination < address + 16) { munmap(memory, page_size); return nullptr; }
            absolute(17, destination);
            memory[count++] = 0xd63f0220;
        } else if ((word & 0x7e000000) == 0x34000000) {
            int64_t offset = (word >> 5) & 0x7ffff;
            if (offset & (1 << 18)) offset -= 1 << 19;
            auto destination = address + i * 4 + offset * 4;
            if (destination >= address && destination < address + 16)
                destination = reinterpret_cast<uintptr_t>(memory + offsets[(destination - address) / 4]);
            memory[count++] = ((word ^ 0x01000000u) & ~0x00ffffe0u) | (6 << 5);
            absolute(17, destination);
            memory[count++] = 0xd61f0220;
        } else memory[count++] = word;
    }
    memory[count++] = 0x58000050;
    memory[count++] = 0xd61f0200;
    const uint64_t resume = address + 16;
    std::memcpy(memory + count, &resume, 8);
    count += 2;
    __builtin___clear_cache(reinterpret_cast<char*>(memory), reinterpret_cast<char*>(memory + count));
    if (mprotect(memory, page_size, PROT_READ | PROT_EXEC)) { munmap(memory, page_size); return nullptr; }
    auto page = address & ~(page_size - 1);
    const auto span = ((address + 16 + page_size - 1) & ~(page_size - 1)) - page;
    if (mprotect(reinterpret_cast<void*>(page), span, PROT_READ | PROT_WRITE)) { munmap(memory, page_size); return nullptr; }
    const uint32_t jump[] = {0x58000050, 0xd61f0200};
    std::memcpy(reinterpret_cast<void*>(address), jump, sizeof(jump));
    std::memcpy(reinterpret_cast<void*>(address + 8), &target, sizeof(target));
    __builtin___clear_cache(reinterpret_cast<char*>(address), reinterpret_cast<char*>(address + 16));
    if (mprotect(reinterpret_cast<void*>(page), span, PROT_READ | PROT_EXEC)) _exit(91);
    return memory;
}
}
