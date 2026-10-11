#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>

static constexpr uint32_t input_registry_code[] = {
    0x39404008, 0x52800029, 0x39004009, 0x7100011f, 0x1a9f17e0, 0xd65f03c0
};

static void configureInputRegistry(void* (*lookup)(const char*)) {
    auto init = reinterpret_cast<uintptr_t>(lookup("il2cpp_init"));
    if (!init) _exit(91);
    auto code = reinterpret_cast<unsigned char*>(init - 0x5bd45b4 + 0xc03bf78);
    static constexpr unsigned char expected[] = { 0xfd, 0x7b, 0xba, 0xa9, 0xfc, 0x6f, 0x01, 0xa9, 0xfa, 0x67, 0x02, 0xa9, 0xf8, 0x5f, 0x03, 0xa9, 0xf6, 0x57, 0x04, 0xa9, 0xf4, 0x4f, 0x05, 0xa9, 0x34, 0xdf, 0x00, 0xb0, 0xf3, 0x03, 0x00, 0xaa, 0x88, 0xde, 0x46, 0x39, 0x28, 0x01, 0x00, 0x37, 0x20, 0x9c, 0x00, 0xd0, 0x00, 0x58, 0x42, 0xf9, 0x9b, 0x45, 0x6e, 0x96, 0x80, 0x99, 0x00, 0xd0, 0x00, 0xc0, 0x42, 0xf9, 0x98, 0x45, 0x6e, 0x96 };
    if (std::memcmp(code, expected, sizeof(expected))) {
        std::fprintf(stderr, "Input registry code does not match verified game version\n"); _exit(91);
    }
    const long page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0 || (page_size & (page_size - 1))) _exit(91);
    auto page = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(code) & ~(uintptr_t(page_size) - 1));
    if (reinterpret_cast<uintptr_t>(code) + sizeof(input_registry_code) > reinterpret_cast<uintptr_t>(page) + page_size) _exit(91);
    if (mprotect(page, page_size, PROT_READ | PROT_WRITE | PROT_EXEC)) _exit(91);
    std::memcpy(code, input_registry_code, sizeof(input_registry_code));
    __builtin___clear_cache(reinterpret_cast<char*>(code), reinterpret_cast<char*>(code + sizeof(input_registry_code)));
    if (mprotect(page, page_size, PROT_READ | PROT_EXEC)) _exit(91);
    std::fprintf(stderr, "Input custom registry: verified empty; built-in registration unchanged\n");
}
