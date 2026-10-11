#pragma once
#include "liveness_classes.h"
namespace LivenessDispatchCache {
using State = LivenessClassCache::State;
struct Entry {
    std::atomic<uintptr_t> klass{0};
    uintptr_t descriptor = 0;
    unsigned kind = 0;
};
static constexpr size_t capacity = 16384;
static Entry* entries;
static std::atomic<uintptr_t>* initialized;
static void (*original_init)(void*);
static void (*original_generic)(void*, State*);
static void (*traverse_array)(void*, State*);
static bool (*traverse_object)(void*, bool, void*, State*);
static bool ready(void* klass) {
    uint16_t bits;
    std::memcpy(&bits, static_cast<char*>(klass) + 0x135, 2);
    return bits & 256;
}
static void init(void* klass) {
    const auto key = reinterpret_cast<uintptr_t>(klass);
    const auto hash = ((key >> 4) * 11400714819323198485ull) & (capacity - 1);
    for (size_t probe = 0; probe < 8; ++probe) {
        auto& entry = initialized[(hash + probe) & (capacity - 1)];
        auto present = entry.load(std::memory_order_acquire);
        if (present == key) {
            return;
        }
        if (!present) {
            original_init(klass);
            if (ready(klass)) {
                uintptr_t empty = 0;
                entry.compare_exchange_strong(empty, key, std::memory_order_release);
            }
            return;
        }
    }
    original_init(klass);
}
struct Properties {
    uintptr_t descriptor;
    unsigned kind;
};
static Properties compute(void* klass) {
    uintptr_t descriptor;
    std::memcpy(&descriptor, static_cast<char*>(klass) + 8, 8);
    auto rank = *reinterpret_cast<unsigned char*>(static_cast<char*>(klass) + 0x132);
    return {descriptor, descriptor & 1 ? 0u : rank ? 1u : 2u};
}
static Properties get(void* klass) {
    const auto key = reinterpret_cast<uintptr_t>(klass);
    const auto hash = ((key >> 4) * 11400714819323198485ull) & (capacity - 1);
    for (size_t probe = 0; probe < 8; ++probe) {
        auto& entry = entries[(hash + probe) & (capacity - 1)];
        auto present = entry.klass.load(std::memory_order_acquire);
        if (present == key) {
            return {entry.descriptor, entry.kind};
        }
        if (!present) {
            uintptr_t empty = 0;
            if (entry.klass.compare_exchange_strong(empty, 1, std::memory_order_acq_rel)) {
                auto value = compute(klass);
                entry.descriptor = value.descriptor;
                entry.kind = value.kind;
                entry.klass.store(key, std::memory_order_release);
                return value;
            }
        }
    }
    return compute(klass);
}
static void generic(void* object, State* state) {
    auto klass = reinterpret_cast<void*>(*static_cast<uintptr_t*>(object) & ~uintptr_t(1));
    auto info = get(klass);
    if (info.kind == 0) {
        for (unsigned i = 0; i < 62; ++i)
            if ((info.descriptor >> (63 - i)) & 1)
                LivenessClassCache::add(static_cast<void**>(object)[i], state);
    } else if (info.kind == 1)
        traverse_array(object, state);
    else
        traverse_object(object, false, klass, state);
}
static void install(Managed::Lookup lookup) {
    entries = static_cast<Entry*>(
        mmap(nullptr, capacity * sizeof(Entry), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    initialized = static_cast<std::atomic<uintptr_t>*>(
        mmap(nullptr, capacity * sizeof(*initialized), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (entries == MAP_FAILED || initialized == MAP_FAILED)
        Managed::fail("dispatch cache allocation");
    for (size_t i = 0; i < capacity; ++i) {
        new (entries + i) Entry();
        new (initialized + i) std::atomic<uintptr_t>(0);
    }
    auto base = reinterpret_cast<uintptr_t>(lookup("il2cpp_init")) - 0x5bd45b4;
    const uint32_t code[] = {0xd10083ff, 0xa9014ffe, 0x9104d408, 0x79400108};
    original_init = reinterpret_cast<decltype(original_init)>(
        MetadataItems::hook(base + 0x5c2f280, code, reinterpret_cast<void*>(init)));
    traverse_array = reinterpret_cast<decltype(traverse_array)>(base + 0x5c184a0);
    traverse_object = reinterpret_cast<decltype(traverse_object)>(base + 0x5c185d4);
}
} // namespace LivenessDispatchCache
