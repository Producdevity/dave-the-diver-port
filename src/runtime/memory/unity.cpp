#include "unity.h"
#include "../managed/arm64_hook.h"
#include "free_pages.h"
#include "object_index.h"
#include "shader_cache.h"

namespace UnityMemory {
static uintptr_t base;
static void *hook(uintptr_t address, const uint32_t *expected, void *target) {
    auto result = Arm64Hook::install(address, expected, target);
    if (!result)
        Managed::fail("Unity memory hook ABI");
    return result;
}

using ObjectIndex::Map;
using ObjectIndex::original_rehash;
void compact_index() {
    auto manager = *reinterpret_cast<void **>(base + 0x1890c80);
    if (!manager)
        Managed::fail("serialized object index geometry");
    auto lock = reinterpret_cast<void (*)(void *, int)>(base + 0x925a58);
    auto unlock = reinterpret_cast<void (*)(void *, int)>(base + 0x924240);
    lock(manager, 3);
    auto owner = *reinterpret_cast<unsigned char **>(static_cast<char *>(manager) + 0x70);
    if (!owner)
        Managed::fail("serialized object index geometry");
    auto map = reinterpret_cast<Map *>(owner + 0x68);
    const uint64_t capacity = (uint64_t(map->mask) + 32) / 32;
    if (!map->data || !capacity || (capacity & (capacity - 1)) || map->mask != (capacity - 1) * 32 ||
        map->count > capacity)
        Managed::fail("serialized object index geometry");
    uint64_t target = capacity;
    while (target > 32768 && uint64_t(map->count) * 10 <= target * 3)
        target /= 2;
    if (target < capacity) {
        const auto count = map->count;
        const auto label = map->label;
        auto resize = original_rehash ? original_rehash : reinterpret_cast<void (*)(Map *, int)>(base + 0x933d5c);
        resize(map, (target - 1) * 32);
        if (map->count != count || map->label != label || map->mask != (target - 1) * 32 ||
            map->remaining != target * 2 / 3 - count)
            Managed::fail("serialized object index geometry");
    }
    unlock(manager, 3);
}
static void lazy_serialization() {
    const uint32_t lookup[] = {0xd10183ff, 0xa9035ffe, 0xa90457f6, 0xa9054ff4};
    if (std::memcmp(reinterpret_cast<void *>(base + 0x914658), lookup, sizeof lookup))
        Managed::fail("serialization lookup ABI");
    constexpr uintptr_t calls[] = {0x9148f0, 0x914908, 0x914924, 0x914940, 0x914958};
    for (auto off : calls) {
        auto expected = 0x94000000u | uint32_t((0x9149e8 - off) / 4);
        if (*reinterpret_cast<uint32_t *>(base + off) != expected)
            Managed::fail("serialization constructor ABI");
    }
    const size_t size = FreePages::page_size;
    const auto address = (base + calls[0]) & ~(size - 1);
    if (((base + calls[4] + 3) & ~(size - 1)) != address)
        Managed::fail("serialization patch span");
    auto page = reinterpret_cast<void *>(address);
    if (mprotect(page, size, PROT_READ | PROT_WRITE))
        Managed::fail("serialization patch write");
    for (auto off : calls)
        *reinterpret_cast<uint32_t *>(base + off) = 0xd503201f;
    __builtin___clear_cache(reinterpret_cast<char *>(base + calls[0]), reinterpret_cast<char *>(base + calls[4] + 4));
    if (mprotect(page, size, PROT_READ | PROT_EXEC))
        Managed::fail("serialization patch execute");
}
void install(uintptr_t unity) {
    if (base || !unity)
        Managed::fail("Unity memory installation order");
    const auto page = sysconf(_SC_PAGESIZE);
    if (page <= 0 || (page & (page - 1)))
        Managed::fail("Unity memory page size");
    base = ShaderCache::base = ObjectIndex::base = unity;
    FreePages::page_size = JobPages::page_size = size_t(page);
    lazy_serialization();
    const uint32_t insert_code[] = {0xf9400429, 0x528003e8, 0xd360fd2a, 0x927ef52b};
    FreePages::original_insert = reinterpret_cast<decltype(FreePages::original_insert)>(
        hook(base + 0x1282fc4, insert_code, reinterpret_cast<void *>(FreePages::insert)));
    const uint32_t choose_code[] = {0xa9bd5ffe, 0xa90157f6, 0xa9024ff4, 0xf943b408};
    JobPages::original_choose = reinterpret_cast<decltype(JobPages::original_choose)>(
        hook(base + 0x67c184, choose_code, reinterpret_cast<void *>(JobPages::choose)));
    ShaderCache::load_chunk = reinterpret_cast<decltype(ShaderCache::load_chunk)>(base + 0x7f721c);
    ShaderCache::clear_chunk = reinterpret_cast<decltype(ShaderCache::clear_chunk)>(base + 0x7dbf5c);
    const uint32_t get_code[] = {0xd10183ff, 0xa9016ffe, 0xa90267fa, 0xa9035ff8};
    const uint32_t release_code[] = {0x3944b808, 0x34000048, 0xd65f03c0, 0xf9400808};
    const uint32_t init_code[] = {0xd10203ff, 0xf90013fe, 0xa9036ffc, 0xa90467fa};
    ShaderCache::original_get = reinterpret_cast<decltype(ShaderCache::original_get)>(
        hook(base + 0x7f72e0, get_code, reinterpret_cast<void *>(ShaderCache::get_program)));
    ShaderCache::original_release = reinterpret_cast<decltype(ShaderCache::original_release)>(
        hook(base + 0x7f7950, release_code, reinterpret_cast<void *>(ShaderCache::release_program)));
    ShaderCache::original_initialize = reinterpret_cast<decltype(ShaderCache::original_initialize)>(
        hook(base + 0x7f6e78, init_code, reinterpret_cast<void *>(ShaderCache::initialize)));
    const uint32_t rehash_code[] = {0xa9be57fe, 0xa9014ff4, 0x11007c28, 0x7100003f};
    ObjectIndex::original_rehash = reinterpret_cast<decltype(ObjectIndex::original_rehash)>(
        hook(base + 0x933d5c, rehash_code, reinterpret_cast<void *>(ObjectIndex::rehash)));
}
} // namespace UnityMemory
