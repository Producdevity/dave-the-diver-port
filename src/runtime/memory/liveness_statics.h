#pragma once
#include "liveness_dispatch.h"
namespace LivenessStaticCache {
using State = LivenessClassCache::State;
struct Record {
    void* address;
    void* structure;
    void* field;
    void* scalar_statics;
    alignas(8) unsigned char field_bytes[32];
    alignas(8) unsigned char type_bytes[16];
};
struct Entry {
    std::atomic<uintptr_t> klass{0};
    uint32_t first = 0, count = 0;
};
struct Classes {
    void** data;
    uint64_t length, capacity;
};
static Entry* entries;
static Record* records;
static constexpr size_t capacity = 32768, record_capacity = 65536, local_capacity = 512;
static std::atomic<size_t> used{0};
static uintptr_t base;
static Classes* (*classes)();
static void* (*get_fields)(void*, void**);
static bool (*normal_static)(void*);
static bool (*contains_references)(void*);
static bool (*is_structure)(void*);
static bool (*is_generic)(void*);
static void* (*type_class)(void*);
static void (*static_value)(void*, void*);
static bool (*traverse_structure)(void*, bool, void*, State*);
static void (*traverse_objects)(State*);
static void* corlib;
static void* pointer(const void* object, size_t offset) {
    void* result;
    std::memcpy(&result, static_cast<const char*>(object) + offset, sizeof result);
    return result;
}
static bool ready(void* klass) {
    uint16_t flags;
    std::memcpy(&flags, static_cast<char*>(klass) + 0x135, 2);
    return flags & (1u << 8);
}
static Record field_record(void* klass, void* field) {
    auto type = pointer(field, 8);
    int32_t offset;
    std::memcpy(&offset, static_cast<char*>(field) + 24, 4);
    if (is_structure(type)) {
        auto structure = is_generic(type) ? pointer(pointer(type, 0), 24) : type_class(type);
        if (!structure)
            Managed::fail("static liveness struct class");
        return {static_cast<char*>(pointer(klass, 0xb8)) + offset, structure, field, nullptr, {}, {}};
    }
    Record record{nullptr, nullptr, field, nullptr, {}, {}};
    auto owner = pointer(field, 16);
    if (ready(owner))
        record.scalar_statics = pointer(owner, 0xb8);
    std::memcpy(record.field_bytes, field, sizeof record.field_bytes);
    std::memcpy(record.type_bytes, type, sizeof record.type_bytes);
    return record;
}
static void dispatch(const Record&, State*);
static size_t gather(void* klass, Record* output, size_t limit, State* state = nullptr) {
    size_t count = 0;
    void* iterator = nullptr;
    while (auto field = get_fields(klass, &iterator)) {
        if (!normal_static(field) || !contains_references(field))
            continue;
        if (count == limit && !state)
            return SIZE_MAX;
        auto record = field_record(klass, field);
        if (count < limit)
            output[count] = record;
        ++count;
        if (state)
            dispatch(record, state);
    }
    return count > limit ? SIZE_MAX : count;
}
static void dispatch(const Record& record, State* state) {
    if (record.structure)
        traverse_structure(record.address, true, record.structure, state);
    else {
        alignas(8) unsigned char field[32];
        std::memcpy(field, record.field_bytes, sizeof field);
        auto type = record.type_bytes;
        std::memcpy(field + 8, &type, sizeof type);
        alignas(8) unsigned char owner[0x138]{};
        if (record.scalar_statics) {
            LivenessDispatchCache::init(pointer(record.field_bytes, 16));
            std::memcpy(owner + 0xb8, &record.scalar_statics, 8);
            uint16_t flags = 256;
            std::memcpy(owner + 0x135, &flags, 2);
            auto shadow = owner;
            std::memcpy(field + 16, &shadow, 8);
        }
        void* object = nullptr;
        static_value(field, &object);
        if (object)
            LivenessClassCache::add(object, state);
    }
}
static void walk_class(void* klass, State* state) {
    void* iterator = nullptr;
    while (auto field = get_fields(klass, &iterator))
        if (normal_static(field) && contains_references(field))
            dispatch(field_record(klass, field), state);
}
static void process(void* klass, State* state) {
    const auto key = reinterpret_cast<uintptr_t>(klass);
    const auto hash = ((key >> 4) * 11400714819323198485ull) & (capacity - 1);
    for (size_t probe = 0; probe < 16; ++probe) {
        auto& entry = entries[(hash + probe) & (capacity - 1)];
        auto present = entry.klass.load(std::memory_order_acquire);
        if (present == key) {

            for (size_t i = 0; i < entry.count; ++i)
                dispatch(records[entry.first + i], state);
            return;
        }
        if (!present) {
            if (pointer(klass, 0) != corlib && !ready(klass))
                return;
            uintptr_t empty = 0;
            if (entry.klass.compare_exchange_strong(empty, 1, std::memory_order_acq_rel)) {
                Record local[local_capacity];
                const auto count = pointer(klass, 0) == corlib ? 0 : gather(klass, local, local_capacity, state);
                if (count == SIZE_MAX) {
                    entry.klass.store(0, std::memory_order_release);
                    return;
                }
                const auto first = used.fetch_add(count);
                if (first > record_capacity || count > record_capacity - first) {
                    entry.klass.store(0, std::memory_order_release);
                    return;
                }
                for (size_t i = 0; i < count; ++i)
                    records[first + i] = local[i];
                entry.first = first;
                entry.count = count;
                entry.klass.store(key, std::memory_order_release);
                return;
            }
        }
    }
    if (pointer(klass, 0) != corlib && ready(klass))
        walk_class(klass, state);
}
static void calculate(State* state) {
    const auto collection = classes();
    for (auto block = state->process->first; block; block = block->next)
        block->next_item = reinterpret_cast<void**>(reinterpret_cast<char*>(block) + 24);
    for (size_t i = 0; i < (collection->length & 0x1fffffffffffffffull); ++i)
        if (collection->data[i])
            process(collection->data[i], state);
    traverse_objects(state);
    LivenessClassCache::filter(state);
}
static void install(Managed::Lookup lookup) {
    base = reinterpret_cast<uintptr_t>(lookup("il2cpp_init")) - 0x556d93c;
    entries = static_cast<Entry*>(
        mmap(nullptr, capacity * sizeof(Entry), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    records = static_cast<Record*>(
        mmap(nullptr, record_capacity * sizeof(Record), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (entries == MAP_FAILED || records == MAP_FAILED)
        Managed::fail("static liveness cache allocation");
    for (size_t i = 0; i < capacity; ++i)
        new (entries + i) Entry();

    classes = reinterpret_cast<decltype(classes)>(base + 0x55caf44);
    get_fields = reinterpret_cast<decltype(get_fields)>(base + 0x55c8484);
    normal_static = reinterpret_cast<decltype(normal_static)>(base + 0x55c4d64);
    contains_references = reinterpret_cast<decltype(contains_references)>(base + 0x55b1a24);
    is_structure = reinterpret_cast<decltype(is_structure)>(base + 0x55c1d2c);
    is_generic = reinterpret_cast<decltype(is_generic)>(base + 0x55c1af4);
    type_class = reinterpret_cast<decltype(type_class)>(base + 0x55c1cd8);
    static_value = reinterpret_cast<decltype(static_value)>(base + 0x55c4bf0);
    traverse_structure = reinterpret_cast<decltype(traverse_structure)>(base + 0x55b1844);
    traverse_objects = reinterpret_cast<decltype(traverse_objects)>(base + 0x55b14c0);
    corlib = pointer(reinterpret_cast<void*>(base + 0xcf277a0), 0);
    const uint32_t expected[] = {0xd10183ff, 0xf9000bfe, 0xa90267fa, 0xa9035ff8};
    MetadataItems::hook(base + 0x55b1b40, expected, reinterpret_cast<void*>(calculate));
    const uint32_t generic_code[] = {0xf9400008, 0xaa0103e3, 0x927ff902, 0x39402048};
    LivenessDispatchCache::original_generic = reinterpret_cast<decltype(LivenessDispatchCache::original_generic)>(
        MetadataItems::hook(base + 0x55b1558, generic_code, reinterpret_cast<void*>(LivenessDispatchCache::generic)));
}
} // namespace LivenessStaticCache
