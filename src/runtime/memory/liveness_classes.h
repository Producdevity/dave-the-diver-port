#pragma once
#include "../liveness_headers.h"
#include "method_items.h"
#include <new>
namespace LivenessClassCache {
struct Entry {
    std::atomic<uintptr_t> klass{0};
    uintptr_t filter = 0;
    unsigned flags = 0;
};
struct Block {
    void** next_item;
    Block* previous;
    Block* next;
};
struct Iterator {
    void* array;
    Block* block;
    void** position;
};
struct Array {
    Block* first;
    Block* current;
    Iterator* iterator;
};
struct State {
    Array* all;
    void* filter;
    Array* process;
    void* userdata;
    void (*callback)(void**, int, void*);
    void* reallocate;
    int depth;
};
static Entry* table;
static uintptr_t base;
static void (*push)(Array*, void*, State*);
static void (*original_filter)(State*);
static bool (*read_compressed_word)(uintptr_t, uint64_t&);
static bool (*write_compressed_word)(uintptr_t, uint64_t);
static void (*clear_compressed_words)();
static uintptr_t word(const void* address) {
    uint64_t value;
    if (read_compressed_word && read_compressed_word(uintptr_t(address), value))
        return value;
    std::memcpy(&value, address, sizeof value);
    return value;
}
static void write_word(void* address, uintptr_t value) {
    if (write_compressed_word && write_compressed_word(uintptr_t(address), value))
        return;
    std::memcpy(address, &value, sizeof value);
}

static constexpr size_t capacity = 16384;
static unsigned compute(void* klass, void* filter) {
    auto data = static_cast<unsigned char*>(klass);
    uint16_t bits;
    std::memcpy(&bits, data + 0x135, 2);
    unsigned flags = (bits & (1u << 5)) ? 1 : 0;
    bool match = true;
    if (filter) {
        const unsigned depth =
            *static_cast<unsigned char*>(static_cast<void*>(static_cast<unsigned char*>(filter) + 0x130));
        if (!depth)
            Managed::fail("liveness filter hierarchy");
        if (data[0x130] < depth)
            match = false;
        else {
            void** parents = nullptr;
            std::memcpy(&parents, data + 0xc8, sizeof parents);
            if (!parents)
                Managed::fail("liveness parent hierarchy");
            match = parents[depth - 1] == filter;
        }
    }
    return flags | (match ? 2 : 0);
}
static unsigned properties(void* klass, void* filter) {
    const auto key = reinterpret_cast<uintptr_t>(klass), selector = reinterpret_cast<uintptr_t>(filter);
    const auto hash = ((key >> 4) ^ (selector >> 4) * 11400714819323198485ull) & (capacity - 1);
    for (size_t probe = 0; probe < 8; ++probe) {
        auto& entry = table[(hash + probe) & (capacity - 1)];
        auto present = entry.klass.load(std::memory_order_acquire);
        if (present == key && entry.filter == selector) {
            return entry.flags;
        }
        if (!present) {
            uintptr_t empty = 0;
            if (entry.klass.compare_exchange_strong(empty, 1, std::memory_order_acq_rel)) {
                entry.filter = selector;
                entry.flags = compute(klass, filter);
                entry.klass.store(key, std::memory_order_release);
                return entry.flags;
            }
        }
    }
    return compute(klass, filter);
}
static void* next(Array* array) {
    auto& cursor = *array->iterator;
    if (cursor.position == cursor.block->next_item) {
        if (!cursor.block->next)
            return nullptr;
        cursor.block = cursor.block->next;
        cursor.position = reinterpret_cast<void**>(reinterpret_cast<char*>(cursor.block) + 24);
        if (cursor.position == cursor.block->next_item)
            return nullptr;
    }
    return *cursor.position++;
}
static void filter(State* state) {
    void* batch[64];
    int count = 0;
    while (auto object = next(state->all)) {
        auto klass = reinterpret_cast<void*>(word(object) & ~uintptr_t(1));
        if (properties(klass, state->filter) & 2)
            batch[count++] = object;
        if (count == 64) {
            state->callback(batch, count, state->userdata);
            count = 0;
        }
    }
    if (count)
        state->callback(batch, count, state->userdata);
}
static bool add(void* object, State* state) {
    if (!object)
        return false;
    auto header = word(object);
    if (header & 1)
        return false;
    const auto flags = properties(reinterpret_cast<void*>(header), state->filter);
    if (flags & 3) {
        push(state->all, object, state);
        write_word(object, header | 1);
    }
    if (flags & 1) {
        push(state->process, object, state);
        return true;
    }
    return false;
}

static void finalize(State* state) {
    auto& cursor = *state->all->iterator;
    cursor.block = state->all->first;
    cursor.position = reinterpret_cast<void**>(reinterpret_cast<char*>(cursor.block) + 24);
    while (auto object = next(state->all))
        write_word(object, word(object) & ~uintptr_t(1));
    if (clear_compressed_words)
        clear_compressed_words();
}
static void install(Managed::Lookup lookup) {
    base = reinterpret_cast<uintptr_t>(lookup("il2cpp_init")) - 0x5bd45b4;
    table = static_cast<Entry*>(
        mmap(nullptr, capacity * sizeof(Entry), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (table == MAP_FAILED)
        Managed::fail("liveness class cache table");
    for (size_t i = 0; i < capacity; ++i)
        new (table + i) Entry();
    const uint32_t filter_code[] = {0xa9be7bfd, 0xa9014ff4, 0xd10803ff, 0xf9400008};
    const uint32_t add_code[] = {0xf81e0ffe, 0xa9014ff4, 0xf9400008, 0xaa0003f3};
    const uint32_t null_code = 0xb40005c0;
    if (std::memcmp(reinterpret_cast<void*>(base + 0x5c186f8), &null_code, 4))
        Managed::fail("liveness null guard");
    push = reinterpret_cast<void (*)(Array*, void*, State*)>(base + 0x5c17fc0);
    original_filter = reinterpret_cast<void (*)(State*)>(
        MetadataItems::hook(base + 0x5c1831c, filter_code, reinterpret_cast<void*>(filter)));
    MetadataItems::hook(base + 0x5c186fc, add_code, reinterpret_cast<void*>(add));
    const uint32_t finalize_code[] = {0xf9400009, 0xf9400128, 0xf9400929, 0xaa0803ea};
    MetadataItems::hook(base + 0x5c181a4, finalize_code, reinterpret_cast<void*>(finalize));
}
} // namespace LivenessClassCache
