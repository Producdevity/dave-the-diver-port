#pragma once
#include "api.h"
#include <string>

namespace SceneObjects {
using namespace Managed;
inline void* object_type;
inline void* gameobject_type;
inline void* component_type;

inline void initialize() {
    if (object_type)
        return;
    object_type = type("UnityEngine.CoreModule", "UnityEngine", "Object");
    gameobject_type = type("UnityEngine.CoreModule", "UnityEngine", "GameObject");
    component_type = type("UnityEngine.CoreModule", "UnityEngine", "Component");
}

inline void* unbox(void* value) {
    if (!value)
        fail("scene result");
    return api<void* (*)(void*)>("il2cpp_object_unbox")(value);
}

inline uintptr_t retain(void* value) {
    return api<uintptr_t (*)(void*, bool)>("il2cpp_gchandle_new")(value, false);
}

inline void release(uintptr_t handle) {
    api<void (*)(uintptr_t)>("il2cpp_gchandle_free")(handle);
}

inline void* target(uintptr_t handle) {
    return api<void* (*)(uintptr_t)>("il2cpp_gchandle_get_target")(handle);
}

inline void* gameobject(void* component) {
    return call(method(component_type, "get_gameObject", 0), component);
}

inline std::string text(void* value) {
    if (!value)
        return {};
    const auto count = api<int (*)(void*)>("il2cpp_string_length")(value);
    if (count < 0 || count > 4096)
        fail("scene identifier length");
    const auto characters = api<const uint16_t* (*)(void*)>("il2cpp_string_chars")(value);
    std::string result;
    result.reserve(count);
    for (int i = 0; i < count; ++i) {
        if (characters[i] > 127)
            fail("scene identifier encoding");
        result.push_back(char(characters[i]));
    }
    return result;
}
} // namespace SceneObjects
