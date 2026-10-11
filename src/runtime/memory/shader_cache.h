#pragma once
#include "../managed/api.h"
#include <mutex>
#include <unordered_map>

namespace UnityMemory::ShaderCache {
static uintptr_t base;
static void (*original_initialize)(void *, void *, void *, void *, void *, unsigned, int, unsigned);
static bool (*load_chunk)(void *, unsigned);
static void (*clear_chunk)(void *);
static std::mutex cache_mutex;
static std::unordered_map<void *, unsigned> readers;
static bool (*original_get)(void *, unsigned, void **, unsigned *);
static void (*original_release)(void *, unsigned);
template <class T> static T read(const void *p, size_t offset) {
    T result;
    std::memcpy(&result, static_cast<const unsigned char *>(p) + offset, sizeof result);
    return result;
}
static bool single_chunk(void *self) {
    return read<size_t>(self, 0x10) == 1 && !read<uint8_t>(self, 0x12c) && !read<uint8_t>(self, 0x12d) &&
           !read<uint8_t>(self, 0x12e);
}
static bool get_program(void *self, unsigned index, void **output, unsigned *size) {
    if (!single_chunk(self))
        return original_get(self, index, output, size);
    *output = nullptr;
    *size = 0;
    std::lock_guard<std::mutex> lock(cache_mutex);
    auto chunk = read<unsigned char *>(self, 0);
    if (!read<size_t>(chunk, 0x10)) {
        if (!load_chunk(self, 0)) {
            clear_chunk(chunk);
            return false;
        }
    }
    auto data = read<unsigned char *>(chunk, 0);
    auto length = read<size_t>(chunk, 0x10);
    bool valid = false;
    if (data && length >= 4) {
        auto count = read<unsigned>(data, 0);
        if (index < count && 4 + uint64_t(count) * 12 <= length) {
            auto row = data + 4 + size_t(index) * 12;
            auto offset = read<unsigned>(row, 0), bytes = read<unsigned>(row, 4), segment = read<unsigned>(row, 8);
            if (!segment && offset < length && bytes <= length - offset) {
                ++readers[self];
                *output = data + offset;
                *size = bytes;
                valid = true;
            }
        }
    }
    if (!valid && !readers.count(self))
        clear_chunk(chunk);
    return valid;
}
static void release_program(void *self, unsigned index) {
    if (!single_chunk(self)) {
        original_release(self, index);
        return;
    }
    std::lock_guard<std::mutex> lock(cache_mutex);
    auto found = readers.find(self);
    if (found == readers.end())
        return;
    if (!--found->second) {
        clear_chunk(read<void *>(self, 0));
        readers.erase(found);
    }
}
static void initialize(void *self, void *blob, void *offsets, void *packed, void *unpacked, unsigned flags,
                       int platform, unsigned maximum) {
    original_initialize(self, blob, offsets, packed, unpacked, flags, platform, maximum);
    auto data = static_cast<unsigned char *>(self);
    auto count = *reinterpret_cast<size_t *>(data + 0x10);
    if (count == 1 && !data[0x12c] && !data[0x12d] && data[0x12e]) {
        auto chunk = read<unsigned char *>(self, 0);
        auto header = read<unsigned char *>(chunk, 0);
        auto length = read<size_t>(chunk, 0x10);
        if (!header || length < 4 || 4 + uint64_t(read<unsigned>(header, 0)) * 12 > length)
            Managed::fail("Unity shader cache geometry");

        data[0x12e] = 0;
        clear_chunk(chunk);
        return;
    }
    if (data[0x12c] || !data[0x12d] || !data[0x12e] || count < 2)
        return;
    if (count > 65536)
        Managed::fail("Unity shader cache geometry");
    auto chunks = *reinterpret_cast<unsigned char **>(data);

    auto clear = reinterpret_cast<void (*)(void *)>(base + 0x7de264);
    for (size_t i = 1; i < count; ++i)
        clear(chunks + i * 32);
    const int empty = -1;
    reinterpret_cast<void (*)(void *, size_t, const int *)>(base + 0x7f943c)(data + 0x100, 1, &empty);
    if (*reinterpret_cast<size_t *>(data + 0x110) != 1)
        Managed::fail("Unity shader cache geometry");
    data[0x12e] = 0;
}
} // namespace UnityMemory::ShaderCache
