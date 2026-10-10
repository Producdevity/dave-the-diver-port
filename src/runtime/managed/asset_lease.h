#pragma once
#include "scene_objects.h"

namespace AssetLeases {
using namespace Managed;

class Root {
    uintptr_t handle;

public:
    explicit Root(void* object) : handle(object ? SceneObjects::retain(object) : 0) {
        if (!handle)
            fail("asset operation root");
    }
    Root(const Root&) = delete;
    Root& operator=(const Root&) = delete;
    ~Root() { SceneObjects::release(handle); }
};

inline void* addressables() {
    return type("Unity.Addressables", "UnityEngine.AddressableAssets", "Addressables");
}

inline void* unbox(void* object) { return SceneObjects::unbox(object); }

inline void* load_operation() {
    static void* cached = nullptr;
    if (cached)
        return cached;
    auto owner = addressables();
    void* cursor = nullptr;
    void* generic = nullptr;
    while (auto candidate = api<void* (*)(void*, void**)>("il2cpp_class_get_methods")(owner, &cursor)) {
        if (std::strcmp(api<const char* (*)(void*)>("il2cpp_method_get_name")(candidate), "LoadAssetAsync") ||
            api<unsigned (*)(void*)>("il2cpp_method_get_param_count")(candidate) != 1 ||
            !api<bool (*)(void*)>("il2cpp_method_is_generic")(candidate))
            continue;
        auto parameter = api<void* (*)(void*, unsigned)>("il2cpp_method_get_param")(candidate, 0);
        auto parameter_class = api<void* (*)(void*)>("il2cpp_class_from_type")(parameter);
        if (!std::strcmp(api<const char* (*)(void*)>("il2cpp_class_get_name")(parameter_class), "Object")) {
            generic = candidate;
            break;
        }
    }
    if (!generic)
        fail("asset LoadAssetAsync definition");
    auto reflection = api<void* (*)(void*, void*)>("il2cpp_method_get_object")(generic, owner);
    Root reflection_root(reflection);
    auto types = api<void* (*)(void*, uintptr_t)>("il2cpp_array_new")(type("mscorlib", "System", "Type"), 1);
    Root types_root(types);
    auto gameobject = type("UnityEngine.CoreModule", "UnityEngine", "GameObject");
    arraySet(types, 0, boxedType(gameobject));
    void* args[] = {types};
    auto inflated = call(method(klass(reflection), "MakeGenericMethod", 1), reflection, args);
    Root inflated_root(inflated);
    // MethodInfo belongs to the native metadata domain, unlike its reflection object.
    cached = api<void* (*)(void*)>("il2cpp_method_get_from_reflection")(inflated);
    if (!cached)
        fail("asset inflated operation");
    return cached;
}

inline void* handle(uintptr_t retained) {
    auto object = retained ? SceneObjects::target(retained) : nullptr;
    if (!object)
        fail("asset handle lifetime");
    return object;
}

inline uintptr_t begin(const char* key) {
    if (!key || !*key)
        fail("asset key");
    auto operation = load_operation();
    auto name = api<void* (*)(const char*)>("il2cpp_string_new")(key);
    Root name_root(name);
    void* args[] = {name};
    auto object = call(operation, nullptr, args);
    if (!object)
        fail("asset operation handle");
    auto retained = SceneObjects::retain(object);
    if (!retained)
        fail("asset operation root");
    return retained;
}

inline bool ready(uintptr_t retained) {
    auto object = handle(retained);
    return *static_cast<bool*>(unbox(call(method(klass(object), "get_IsDone", 0), unbox(object))));
}

inline void* result(uintptr_t retained) {
    auto object = handle(retained);
    if (!ready(retained))
        fail("asset result before completion");
    auto value = call(method(klass(object), "get_Result", 0), unbox(object));
    if (!value)
        fail("asset operation result");
    return value;
}

inline void* wait(uintptr_t retained) {
    auto object = handle(retained);
    auto value = call(method(klass(object), "WaitForCompletion", 0), unbox(object));
    if (!value)
        fail("asset operation result");
    return value;
}

inline void release(uintptr_t& retained) {
    if (!retained)
        return;
    auto object = handle(retained);
    void* conversion_args[] = {unbox(object)};
    auto converted = call(method(klass(object), "op_Implicit", 1), nullptr, conversion_args);
    Root conversion_root(converted);
    void* args[] = {unbox(converted)};
    call(signature(addressables(), "Release", {"AsyncOperationHandle"}), nullptr, args);
    SceneObjects::release(retained);
    retained = 0;
}
} // namespace AssetLeases
