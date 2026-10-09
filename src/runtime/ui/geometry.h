#pragma once
#include "../managed/api.h"

namespace UI {
struct Vector2 { float x, y; };
struct Vector3 { float x, y, z; };

template<class Value> inline Value property(void* object, const char* name) {
    auto value = Managed::call(Managed::method(Managed::klass(object), name, 0), object);
    if (!value) Managed::fail(name);
    return *static_cast<Value*>(Managed::api<void* (*)(void*)>("il2cpp_object_unbox")(value));
}

template<class Value> inline void set_property(void* object, const char* name, Value value) {
    void* arguments[]{&value};
    Managed::call(Managed::method(Managed::klass(object), name, 1), object, arguments);
}

inline void* transform(void* component) {
    auto type = Managed::type("UnityEngine.CoreModule", "UnityEngine", "Component");
    auto result = Managed::call(Managed::method(type, "get_transform", 0), component);
    if (!result) Managed::fail("UI transform");
    return result;
}

inline int screen_dimension(const char* name) {
    auto screen = Managed::type("UnityEngine.CoreModule", "UnityEngine", "Screen");
    auto value = Managed::call(Managed::method(screen, name, 0), nullptr);
    if (!value) Managed::fail(name);
    return *static_cast<int*>(Managed::api<void* (*)(void*)>("il2cpp_object_unbox")(value));
}
}
