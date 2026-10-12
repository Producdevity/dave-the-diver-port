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
static void (*original_field_value)(void*, void*, void*);
static void (*reference_assign)(void**, void*);
static std::atomic<uint64_t> dispatched{0}, bitmap_reads{0}, field_reads{0};
static void field_value(void* object, void* field, void* target) {
    void* type;
    int32_t offset;
    uint32_t flags;
    std::memcpy(&type, static_cast<char*>(field) + 8, 8);
    std::memcpy(&offset, static_cast<char*>(field) + 24, 4);
    std::memcpy(&flags, static_cast<char*>(type) + 8, 4);
    const auto kind = (flags >> 16) & 255;
    if (object && offset >= 0 && !(flags & (1u << 29)) &&
        (kind == 0x0e || kind == 0x12 || kind == 0x14 || kind == 0x1c || kind == 0x1d) &&
        LivenessClassCache::read_compressed_word) {
        uint64_t value;
        if (LivenessClassCache::read_compressed_word(uintptr_t(object) + offset, value)) {
            reference_assign(static_cast<void**>(target), reinterpret_cast<void*>(value));
            ++field_reads;
            return;
        }
    }
    original_field_value(object, field, target);
}

static void (*original_array)(void*, State*);
static void (*process_objects)(State*);
static void* (*array_element_field)(void*, void**);
static bool (*field_has_references)(void*);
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
    auto klass = reinterpret_cast<char*>(LivenessClassCache::word(object) & ~uintptr_t(1));
    const auto descriptor = LivenessClassCache::word(klass + 8);
    ++dispatched;
    if (descriptor & 1) {
        for (unsigned i = 0; i < 62; ++i)
            if ((descriptor >> (63 - i)) & 1) {
                ++bitmap_reads;
                LivenessClassCache::add(
                    reinterpret_cast<void*>(LivenessClassCache::word(static_cast<void**>(object) + i)),
                    state);
            }
    } else if (*reinterpret_cast<unsigned char*>(klass + 0x132))
        traverse_array(object, state);
    else
        traverse_object(object, false, klass, state);
}

static void array(void* object, State* state) {
    auto klass = reinterpret_cast<char*>(LivenessClassCache::word(object) & ~uintptr_t(1));
    auto element = reinterpret_cast<char*>(LivenessClassCache::word(klass + 0x40));
    uint32_t type;
    std::memcpy(&type, element + 0x28, 4);
    if (type & 0x80000000u) {
        original_array(object, state);
        return;
    }
    void* iterator = nullptr;
    if (auto field = array_element_field(element, &iterator))
        field_has_references(field);
    const uint32_t length = uint32_t(LivenessClassCache::word(static_cast<char*>(object) + 24));
    auto slots = reinterpret_cast<void**>(static_cast<char*>(object) + 32);
    size_t added = 0;
    for (uint32_t i = 0; i < length; ++i) {
        added += LivenessClassCache::add(reinterpret_cast<void*>(LivenessClassCache::word(slots + i)), state);
        if (state->depth <= 127 && ((added + 1) & 255) == 0)
            process_objects(state);
    }
}
static void install(Managed::Lookup lookup) {
    entries = static_cast<Entry*>(
        mmap(nullptr, capacity * sizeof(Entry), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    initialized = static_cast<std::atomic<uintptr_t>*>(mmap(nullptr, capacity * sizeof(*initialized),
                                                            PROT_READ | PROT_WRITE,
                                                            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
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
    const uint32_t array_code[] = {0xf81c0ffe, 0xa9015ff8, 0xa90257f6, 0xa9034ff4};
    original_array = reinterpret_cast<decltype(original_array)>(
        MetadataItems::hook(base + 0x5c184a0, array_code, reinterpret_cast<void*>(array)));
    traverse_array = array;
    process_objects = reinterpret_cast<decltype(process_objects)>(base + 0x5c18250);
    array_element_field = reinterpret_cast<decltype(array_element_field)>(base + 0x5c2f214);
    field_has_references = reinterpret_cast<decltype(field_has_references)>(base + 0x5c187b4);
    traverse_object = reinterpret_cast<decltype(traverse_object)>(base + 0x5c185d4);
    const uint32_t field_code[] = {0xb9801829, 0xf9400428, 0xaa0203e1, 0x52800023};
    original_field_value = reinterpret_cast<decltype(original_field_value)>(
        MetadataItems::hook(base + 0x5c2b294, field_code, reinterpret_cast<void*>(field_value)));
    reference_assign = reinterpret_cast<decltype(reference_assign)>(base + 0x5bd0260);
    const uint32_t assign_code[] = {0xf9000001, 0x1401c53e};
    if (std::memcmp(reinterpret_cast<void*>(reference_assign), assign_code, sizeof assign_code))
        Managed::fail("current reference write barrier ABI");
}
} // namespace LivenessDispatchCache
