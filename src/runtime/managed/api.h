#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <unistd.h>

namespace Managed {
using Lookup = void* (*)(const char*);
inline Lookup lookup;

[[noreturn]] inline void fail(const char* operation) {
    std::fprintf(stderr, "Managed adapter failed: %s\n", operation);
    _exit(91);
}

template<class T> inline T api(const char* name) {
    auto address = lookup ? lookup(name) : nullptr;
    if (!address) fail(name);
    return reinterpret_cast<T>(address);
}

inline void* klass(void* object) {
    return api<void* (*)(void*)>("il2cpp_object_get_class")(object);
}

inline void* type(const char* assembly, const char* space, const char* name) {
    auto domain = api<void* (*)()>("il2cpp_domain_get")();
    auto owner = api<void* (*)(void*, const char*)>("il2cpp_domain_assembly_open")(domain, assembly);
    if (!owner) fail(assembly);
    auto image = api<void* (*)(void*)>("il2cpp_assembly_get_image")(owner);
    if (!image) fail(assembly);
    auto result = api<void* (*)(void*, const char*, const char*)>("il2cpp_class_from_name")(image, space, name);
    if (!result) fail(name);
    return result;
}

inline void* method(void* owner, const char* name, int count) {
    auto result = api<void* (*)(void*, const char*, int)>("il2cpp_class_get_method_from_name")(owner, name, count);
    if (!result) fail(name);
    return result;
}

inline void* signature(void* owner, const char* name, std::initializer_list<const char*> parameters) {
    void* cursor = nullptr;
    auto next = api<void* (*)(void*, void**)>("il2cpp_class_get_methods");
    while (auto entry = next(owner, &cursor)) {
        if (std::strcmp(api<const char* (*)(void*)>("il2cpp_method_get_name")(entry), name) ||
            api<unsigned (*)(void*)>("il2cpp_method_get_param_count")(entry) != parameters.size() ||
            api<bool (*)(void*)>("il2cpp_method_is_generic")(entry)) continue;
        bool match = true;
        unsigned index = 0;
        for (auto expected : parameters) {
            auto parameter = api<void* (*)(void*, unsigned)>("il2cpp_method_get_param")(entry, index++);
            auto parameter_class = api<void* (*)(void*)>("il2cpp_class_from_type")(parameter);
            if (std::strcmp(api<const char* (*)(void*)>("il2cpp_class_get_name")(parameter_class), expected)) match = false;
        }
        if (match) return entry;
    }
    fail(name);
}

inline void* call(void* entry, void* self, void** arguments = nullptr) {
    void* exception = nullptr;
    auto value = api<void* (*)(void*, void*, void**, void**)>("il2cpp_runtime_invoke")(entry, self, arguments, &exception);
    if (exception) {
        char message[2048]{};
        api<void (*)(void*, char*, int)>("il2cpp_format_exception")(exception, message, sizeof(message));
        std::fprintf(stderr, "Managed exception: %s\n", message);
        api<void (*)(void*, char*, int)>("il2cpp_format_stack_trace")(exception, message, sizeof(message));
        std::fprintf(stderr, "Managed stack: %s\n", message);
        fail(api<const char* (*)(void*)>("il2cpp_method_get_name")(entry));
    }
    return value;
}

inline void* field(void* object, const char* name) {
    auto result = api<void* (*)(void*, const char*)>("il2cpp_class_get_field_from_name")(klass(object), name);
    if (!result) fail(name);
    return result;
}

inline void* read(void* object, const char* name) {
    void* value = nullptr;
    api<void (*)(void*, void*, void*)>("il2cpp_field_get_value")(object, field(object, name), &value);
    return value;
}

inline void set(void* object, const char* name, void* value) {
    auto offset = api<size_t (*)(void*)>("il2cpp_field_get_offset")(field(object, name));
    api<void (*)(void*, void**, void*)>("il2cpp_gc_wbarrier_set_field")(object, reinterpret_cast<void**>(static_cast<char*>(object) + offset), value);
}

inline uintptr_t length(void* array) {
    return api<uintptr_t (*)(void*)>("il2cpp_array_length")(array);
}

inline void** entries(void* array) {
    return reinterpret_cast<void**>(static_cast<char*>(array) + 32);
}

inline void arraySet(void* array, size_t index, void* value) {
    api<void (*)(void*, void**, void*)>("il2cpp_gc_wbarrier_set_field")(array, entries(array) + index, value);
}

inline void* boxedType(void* owner) {
    return api<void* (*)(void*)>("il2cpp_type_get_object")(api<void* (*)(void*)>("il2cpp_class_get_type")(owner));
}
}
