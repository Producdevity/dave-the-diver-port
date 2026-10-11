#pragma once
#include "method_lookup.h"
#include "readonly_pages.h"
#include <mutex>

namespace LazyMetadata {
using namespace MetadataItems;
static void (*original_setup)(void*, void*);
static void (*original_properties)(void*, void*);
static void (*original_events)(void*, void*);
static void (*original_init)(void*);
static void (*setup_public)(void*);
static bool generic(void* klass) { return field<void*>(klass, 0x60) && !field<uint8_t>(klass, 0x132); }
static bool eligible(void* klass) { return !field<uint8_t>(klass, 0x132); }
static void* definition(void* klass) { return fn<void* (*)(void*)>(0x5c24d90)(field<void*>(klass, 0x60)); }
static void setup(void* klass, void* lock) {
    const auto caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - base;
    if (caller == 0x5c306f8 && eligible(klass) && !field<void*>(klass, 0x98))
        return;
    if (!generic(klass) && eligible(klass)) {
        MetadataItems::setup(klass);
        return;
    }
    if (generic(klass) && !field<void*>(klass, 0x98))
        setup_public(definition(klass));
    original_setup(klass, lock);
}
static void properties(void* klass, void* lock) {
    if (eligible(klass) && reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - base == 0x5c30878)
        return;
    if (generic(klass))
        properties(definition(klass), lock);
    original_properties(klass, lock);
}
static void events(void* klass, void* lock) {
    if (eligible(klass) && reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - base == 0x5c3086c)
        return;
    if (generic(klass))
        events(definition(klass), lock);
    original_events(klass, lock);
}
static void init(void* klass) {
    const auto caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - base;
    original_init(klass);
    // Array interface construction reads the complete method table after Init.
    if (caller == 0x5beaa64)
        setup_public(klass);
}

struct GenericRecord {
    const void* definition;
    const void* class_instance;
    const void* method_instance;
};
static GenericRecord (*original_record)(const void*);
static std::once_flag retained;
static GenericRecord generic_record(const void* record) {
    std::call_once(retained, [] {
        const auto registration = *reinterpret_cast<const char**>(base + 0xdc32400);
        if (!registration)
            Managed::fail("generic metadata registration");
        const auto count = field<uint32_t>(const_cast<char*>(registration), 0x40);
        const auto pointer = field<void*>(const_cast<char*>(registration), 0x48);
        if (!pointer || !count || count > 2000000 ||
            ReadonlyPages::retain(pointer, size_t(count) * 12, "libil2cpp.so") != 1)
            Managed::fail("generic metadata residency");
    });
    return original_record(record);
}

static const unsigned char* type_definition(void* reflection) {
    if (!reflection)
        return nullptr;
    auto type = field<void*>(reflection, 0x10);
    auto bits = field<uint32_t>(type, 8);
    if (bits & (1u << 29))
        return nullptr;
    auto kind = (bits >> 16) & 255;
    if (kind == 0x15) {
        type = field<void*>(field<void*>(type, 0), 0);
        kind = (field<uint32_t>(type, 8) >> 16) & 255;
    }
    if (kind != 0x11 && kind != 0x12)
        return nullptr;
    const auto value = field<const unsigned char*>(type, 0);
    const auto metadata = *reinterpret_cast<const unsigned char**>(base + 0xdc32410);
    const auto header = *reinterpret_cast<void**>(base + 0xdc32418);
    const auto begin = metadata + field<uint32_t>(header, 0xa0);
    const auto size = field<uint32_t>(header, 0xa4);
    const auto address = reinterpret_cast<uintptr_t>(value), first = reinterpret_cast<uintptr_t>(begin);
    if (address < first || address - first >= size || (address - first) % 88)
        Managed::fail("metadata type definition bounds");
    return value;
}
static bool (*original_enum)(void*, void*);
static bool (*original_value_type)(void*, void*);
static uint32_t attributes(void* reflection) {
    if (auto row = type_definition(reflection)) {
        uint32_t value;
        std::memcpy(&value, row + 0x1c, sizeof(value));
        return value;
    }
    return field<uint32_t>(fn<void* (*)(void*)>(0x5c2f038)(reflection), 0x118);
}
static bool is_enum(void* reflection, void* info) {
    if (auto row = type_definition(reflection))
        return (row[0x50] & 2) != 0;
    return original_enum(reflection, info);
}
static bool value_type(void* reflection, void* info) {
    if (auto row = type_definition(reflection))
        return (row[0x50] & 1) != 0;
    return original_value_type(reflection, info);
}

static void install(Managed::Lookup lookup) {
    Managed::lookup = lookup;
    const auto module = reinterpret_cast<uintptr_t>(Managed::api<void* (*)()>("il2cpp_init")) - 0x5bd45b4;
    MetadataItems::install(module);
    const uint32_t expected[] = {0xd10203ff, 0xf90023fe, 0xa9055ff8, 0xa90657f6};
    const uint32_t prop[] = {0xd10143ff, 0xa9025ffe, 0xa90357f6, 0xa9044ff4};
    const uint32_t event[] = {0xd10183ff, 0xa9035ffe, 0xa90457f6, 0xa9054ff4};
    const uint32_t init_code[] = {0xd10083ff, 0xa9014ffe, 0x9104d408, 0x79400108};
    original_setup =
        reinterpret_cast<decltype(original_setup)>(hook(base + 0x5c30368, expected, reinterpret_cast<void*>(setup)));
    original_properties = reinterpret_cast<decltype(original_properties)>(
        hook(base + 0x5c3106c, prop, reinterpret_cast<void*>(properties)));
    original_events =
        reinterpret_cast<decltype(original_events)>(hook(base + 0x5c30f90, event, reinterpret_cast<void*>(events)));
    original_init =
        reinterpret_cast<decltype(original_init)>(hook(base + 0x5c2f05c, init_code, reinterpret_cast<void*>(init)));
    setup_public = fn<void (*)(void*)>(0x5c2f4f4);
    MetadataLookup::install(base);
    const uint32_t record_code[] = { 0x69402809, 0xf00400ab, 0xf00400ad, 0xf9420d6c };
    original_record = reinterpret_cast<decltype(original_record)>(
        hook(base + 0x5c1b52c, record_code, reinterpret_cast<void*>(generic_record)));
    const uint32_t enum_code[] = { 0xa9be57fe, 0xa9014ff4, 0x900132d5, 0x9000ed74 };
    original_enum =
        reinterpret_cast<decltype(original_enum)>(hook(base + 0xb5c2fc8, enum_code, reinterpret_cast<void*>(is_enum)));
    const uint32_t value_code[] = { 0xa9be57fe, 0xa9014ff4, 0xb000e814, 0xaa0003f3 };
    original_value_type = reinterpret_cast<decltype(original_value_type)>(
        hook(base + 0xb5c2ef8, value_code, reinterpret_cast<void*>(value_type)));
    const uint32_t attribute_code[] = { 0xf81f0ffe, 0x9401396d, 0xb9411800, 0xf84107fe };
    if (field<uint32_t>(reinterpret_cast<void*>(base), 0x5be0a90) != 0xd65f03c0)
        Managed::fail("metadata attributes ABI");
    hook(base + 0x5be0a80, attribute_code, reinterpret_cast<void*>(attributes));
}
} // namespace LazyMetadata
