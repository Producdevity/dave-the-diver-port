#pragma once
#include "../managed/api.h"
#include "../managed/arm64_hook.h"
#include <atomic>
#include <cstdint>
#include <cstring>

namespace MetadataItems {
static uintptr_t base;
static void* hook(uintptr_t address, const uint32_t* expected, void* target) {
    auto result = Arm64Hook::install(address, expected, target);
    if (!result)
        Managed::fail("metadata hook ABI");
    return result;
}
struct MethodData {
    void* handle;
    const char* name;
    void* result;
    uint32_t token;
    uint16_t flags, impl, slot, parameters;
    uint8_t unmanaged;
};
struct ParameterData {
    const char* name;
    uint32_t token;
    void* type;
};
struct EntryPoints {
    void* method;
    void* virtual_method;
    uint8_t marshalled;
};
struct Method {
    void* method;
    void* virtual_method;
    void* invoker;
    const char* name;
    void* klass;
    void* result;
    void** parameters;
    void* handle;
    void* generic;
    uint32_t token;
    uint16_t flags, impl, slot;
    uint8_t count, bits;
};
static_assert(sizeof(MethodData) == 40 && sizeof(ParameterData) == 24 && sizeof(EntryPoints) == 24 &&
                  sizeof(Method) == 88,
              "IL2CPP record layouts");
template <class T> static T fn(uintptr_t offset) { return reinterpret_cast<T>(base + offset); }
template <class T> static T& field(void* object, size_t offset) {
    return *reinterpret_cast<T*>(static_cast<unsigned char*>(object) + offset);
}
struct Lock {
    void* state{};
    Lock() { fn<void (*)(void*, void*)>(0x5bcec00)(&state, *reinterpret_cast<void**>(base + 0xd3fdea8)); }
    ~Lock() { fn<void (*)(void*)>(0x5bcec8c)(&state); }
};
static void populate(Method* m, void* klass, uint32_t local, void** parameters) {
    auto d = fn<MethodData (*)(void*, uint32_t)>(0x5c1caf8)(klass, local);
    if (d.parameters > 255)
        _exit(91);
    m->name = d.name;
    m->klass = klass;
    m->result = d.result;
    m->handle = d.handle;
    m->token = d.token;
    m->flags = d.flags;
    m->impl = d.impl;
    m->slot = d.slot;
    m->count = d.parameters;
    m->method = fn<void* (*)(void*, uint32_t)>(0x5c30ccc)(field<void*>(klass, 0), d.token);
    if (field<uint32_t>(klass, 0x28) & 0x80000000u)
        m->virtual_method = fn<void* (*)(void*, uint32_t)>(0x5c30cf0)(field<void*>(klass, 0), d.token);
    if (!m->virtual_method)
        m->virtual_method = m->method;
    m->parameters = parameters;
    for (unsigned i = 0; i < d.parameters; ++i)
        parameters[i] = fn<ParameterData (*)(void*, void*, uint32_t)>(0x5c1cba0)(klass, d.handle, i).type;
    m->generic = fn<void* (*)(void*)>(0x5c1cdfc)(d.handle);
    m->bits = (m->generic ? 1 : 0) | (d.unmanaged << 4);
    if (m->virtual_method)
        m->invoker = fn<void* (*)(void*, uint32_t)>(0x5c30d4c)(field<void*>(klass, 0), d.token);
    else {
        m->invoker = fn<void* (*)()>(0x5c2da20)();
        auto entry = fn<EntryPoints (*)(Method*)>(0x5c30d84)(m);
        m->method = entry.method;
        m->virtual_method = entry.virtual_method;
    }
}
static Method** cache() { return *reinterpret_cast<Method***>(base + 0xdc323f8); }
static uint32_t count() { return field<uint32_t>(*reinterpret_cast<void**>(base + 0xdc32418), 0x34) / 36; }
static int32_t first(void* klass) { return field<int32_t>(field<void*>(klass, 0x68), 0x24); }
static Method* create(void* klass, uint32_t local) {
    auto index = first(klass) + local;
    if (index >= count())
        _exit(91);
    auto result = __atomic_load_n(cache() + index, __ATOMIC_ACQUIRE);
    if (result)
        return result;
    auto d = fn<MethodData (*)(void*, uint32_t)>(0x5c1caf8)(klass, local);
    result = static_cast<Method*>(fn<void* (*)(size_t, size_t)>(0x5c18b48)(1, sizeof(Method)));
    auto parameters = static_cast<void**>(fn<void* (*)(size_t, size_t)>(0x5c18b48)(d.parameters, sizeof(void*)));
    if (!result || (d.parameters && !parameters))
        Managed::fail("metadata method allocation");
    populate(result, klass, local, parameters);
    __atomic_store_n(cache() + index, result, __ATOMIC_RELEASE);
    return result;
}
static Method* (*original_get)(int32_t);
static Method* get(int32_t index) {
    if (index < 0 || uint32_t(index) >= count())
        _exit(91);
    auto result = __atomic_load_n(cache() + index, __ATOMIC_ACQUIRE);
    if (result)
        return result;
    Lock lock;
    result = __atomic_load_n(cache() + index, __ATOMIC_ACQUIRE);
    if (result)
        return result;
    auto header = *reinterpret_cast<void**>(base + 0xdc32418);
    auto metadata = *reinterpret_cast<unsigned char**>(base + 0xdc32410);
    auto row = metadata + field<uint32_t>(header, 0x30) + size_t(index) * 36;
    auto klass = fn<void* (*)(int32_t)>(0x5c1c138)(field<int32_t>(row, 4));
    auto local = index - first(klass);
    if (local < 0 || local >= field<uint16_t>(klass, 0x120))
        _exit(91);
    auto methods = field<Method**>(klass, 0x98);
    if (methods && methods[local]) {
        result = methods[local];
        __atomic_store_n(cache() + index, result, __ATOMIC_RELEASE);
        return result;
    }
    return create(klass, local);
}
static void setup(void* klass) {
    if (field<void*>(klass, 0x98))
        return;
    auto n = field<uint16_t>(klass, 0x120);
    if (!n)
        return;
    auto methods = static_cast<Method**>(fn<void* (*)(size_t, size_t)>(0x5c18b48)(n, sizeof(void*)));
    if (!methods)
        Managed::fail("metadata method table allocation");
    field<Method**>(klass, 0x98) = methods;
    for (uint32_t i = 0; i < n; ++i)
        methods[i] = create(klass, i);
}
struct AttributeMember {
    void* klass;
    uint64_t index;
};
static AttributeMember (*original_attribute_member)(void*, void*);
static AttributeMember attribute_member(void* cursor, void* klass) {
    auto caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - base;
    auto member = original_attribute_member(cursor, klass);
    if (caller == 0x5be7ac8)
        fn<void (*)(void*)>(0x5c2f7dc)(member.klass);
    return member;
}
static void install(uintptr_t module) {
    base = module;
    const uint32_t code[] = { 0xf81d0ffe, 0xa90157f6, 0xa9024ff4, 0xf00400a8 };
    const uint32_t attribute[] = {0xa9be57fe, 0xa9014ff4, 0xaa0103f4, 0xaa0003f5};
    original_attribute_member = reinterpret_cast<decltype(original_attribute_member)>(
        hook(base + 0x5be7bd8, attribute, reinterpret_cast<void*>(attribute_member)));
    original_get = reinterpret_cast<decltype(original_get)>(hook(base + 0x5c1b470, code, reinterpret_cast<void*>(get)));
}
} // namespace MetadataItems
