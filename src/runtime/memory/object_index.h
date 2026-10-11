#pragma once
#include "../managed/api.h"

namespace UnityMemory::ObjectIndex {
static uintptr_t base;
struct Map {
    void *data;
    uint32_t mask, count, remaining;
    uint16_t unused, label;
};
static_assert(sizeof(Map) == 24);
static void (*original_rehash)(Map *, int);
static bool owned(const Map *map) {
    auto manager = *reinterpret_cast<unsigned char **>(base + 0x1893800);
    if (!manager)
        return false;
    auto owner = *reinterpret_cast<unsigned char **>(manager + 0x70);
    return owner && map == reinterpret_cast<Map *>(owner + 0x68);
}
static void rehash(Map *map, int mask) {
    const uint64_t capacity = (uint64_t(map->mask) + 32) / 32;
    if (!owned(map) || capacity < 262144 || mask <= int(map->mask) || uint64_t(map->count) * 5 >= capacity * 4) {
        original_rehash(map, mask);
        return;
    }
    if (!map->data || (capacity & (capacity - 1)) || map->mask != (capacity - 1) * 32)
        Managed::fail("serialized index density geometry");
    unsigned empty = 0;
    auto bytes = static_cast<const unsigned char *>(map->data);
    for (size_t offset = 0; offset <= map->mask; offset += 32) {
        uint32_t hash;
        std::memcpy(&hash, bytes + offset, 4);
        empty += hash == 0xffffffffu;
    }
    const unsigned reserve = (capacity + 4) / 5;
    if (empty > reserve)
        map->remaining = empty - reserve;
    else {
        original_rehash(map, map->mask);
        map->remaining = capacity - reserve - map->count;
    }
    if (!map->remaining || uint64_t(map->count) + map->remaining > capacity - reserve)
        Managed::fail("serialized index density capacity");
}
} // namespace UnityMemory::ObjectIndex
