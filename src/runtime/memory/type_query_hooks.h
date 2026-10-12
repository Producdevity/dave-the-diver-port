#pragma once
#include "type_queries.h"
#include "collector_reads.h"
#include "../managed/arm64_hook.h"
#include <cerrno>
namespace TypeQueryHooks {
inline bool active() {
    return MetadataCompressedCache::active.load(std::memory_order_acquire);
}
inline void install(uintptr_t base) {
    const uint32_t subclass_code[] = {0xa9be57fe, 0xa9014ff4, 0x2a0203f5, 0xaa0103f3};
    if (*reinterpret_cast<uint32_t*>(base + 0x5bd4704) !=
        (0x14000000u | uint32_t((0x5c2fdac - 0x5bd4704) / 4)))
        Managed::fail("subclass export ABI");
    TypeQueries::original_subclass = reinterpret_cast<decltype(TypeQueries::original_subclass)>(
        Arm64Hook::install(base + 0x5c2fdac, subclass_code, reinterpret_cast<void*>(TypeQueries::subclass)));
    if (!TypeQueries::original_subclass)
        Managed::fail("subclass query ABI");
    TypeQueries::active = active;
    TypeQueries::read_word = MetadataCompressedCache::read_cached_word;
    if (*reinterpret_cast<uint32_t*>(base + 0x5bd4f2c) !=
        (0x14000000u | uint32_t((0x5c1e1c0 - 0x5bd4f2c) / 4)))
        Managed::fail("parameter export ABI");
    uintptr_t site = base + 0x5c1e1c0, stub = base + 0x549b100;
    if (*reinterpret_cast<uint32_t*>(site) != 0x39414800 ||
        *reinterpret_cast<uint32_t*>(site + 4) != 0xd65f03c0)
        Managed::fail("parameter count ABI");
    if (mprotect(reinterpret_cast<void*>(stub & ~uintptr_t(4095)), 4096, PROT_READ | PROT_WRITE))
        Managed::fail("parameter stub write");
    for (unsigned i = 0; i < 4; ++i)
        if (reinterpret_cast<uint32_t*>(stub)[i])
            Managed::fail("parameter stub ownership");
    const uint32_t code[] = {0x58000050, 0xd61f0200};
    uintptr_t target = uintptr_t(TypeQueries::parameters);
    std::memcpy(reinterpret_cast<void*>(stub), code, sizeof code);
    std::memcpy(reinterpret_cast<void*>(stub + 8), &target, 8);
    __builtin___clear_cache(reinterpret_cast<char*>(stub), reinterpret_cast<char*>(stub + 16));
    if (mprotect(reinterpret_cast<void*>(stub & ~uintptr_t(4095)), 4096, PROT_READ | PROT_EXEC))
        Managed::fail("parameter stub execute");
    auto page = reinterpret_cast<void*>(site & ~uintptr_t(4095));
    if (mprotect(page, 4096, PROT_READ | PROT_WRITE))
        Managed::fail("parameter query write");
    __atomic_store_n(reinterpret_cast<uint32_t*>(site), CollectorLoadHooks::branch(site, stub),
                     __ATOMIC_RELEASE);
    __builtin___clear_cache(reinterpret_cast<char*>(site), reinterpret_cast<char*>(site + 4));
    if (mprotect(page, 4096, PROT_READ | PROT_EXEC))
        Managed::fail("parameter query execute");
    std::fprintf(stderr, "Original subclass queries cached; parameter count reads use encoded metadata\n");
}
}
template <class Store> struct TypeQueryCollector : ReadThroughCollector<Store> {
    static bool install(uintptr_t module, ManagedHeap::CollectorHook::Restore restore) {
        if (!ReadThroughCollector<Store>::install(module, restore))
            return false;
        TypeQueryHooks::install(module);
        return true;
    }
};
