#pragma once
#include "arm64_hook.h"
#include "scene_objects.h"

namespace SceneResidency {
using namespace SceneObjects;
inline uintptr_t base;
inline void* cache_type;
inline uintptr_t initial_cache;
inline unsigned cache_generation;
inline void* (*original_enumerator)(void*, void*);
static void* enumerate(void* self, void* info) {
    auto caller = reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - base;
    auto original = original_enumerator(self, info);
    // Android 1.0.41: only filter the scene loader's enumerator call.
    if (caller != 0x7101a50)
        return original;
    if (!cache_type)
        cache_type = type("Assembly-CSharp", "", "SceneMapLayerDataCache");
    auto held = SceneObjects::retain(original);
    auto source = read(original, "_list");
    if (!source)
        fail("scene enumeration source");
    if (initial_cache)
        SceneObjects::release(initial_cache);
    initial_cache = SceneObjects::retain(source);
    ++cache_generation;
    auto loader = type("Assembly-CSharp", "", "SceneLoader");
    auto next = text(call(method(loader, "get_NextSceneName", 0), nullptr));
    auto current = text(call(method(klass(self), "get_CurrentSceneName", 0), self));
    auto list = api<void* (*)(void*)>("il2cpp_object_new")(klass(source));
    auto list_held = SceneObjects::retain(list);
    call(method(klass(list), ".ctor", 0), list);
    auto count = *static_cast<int*>(unbox(call(method(klass(source), "get_Count", 0), source)));
    unsigned retained = 0;
    bool target_found = false;
    for (int i = 0; i < count; ++i) {
        void* index[] = {&i};
        auto layer = call(method(klass(source), "get_Item", 1), source, index);
        auto k = klass(layer);
        if (k != cache_type)
            fail("scene cache element type");
        auto name = text(read(layer, "SceneName"));
        bool required = false, loaded = false;
        api<void (*)(void*, void*, void*)>("il2cpp_field_get_value")(layer, field(layer, "PreloadAndNotUnloadable"),
                                                                     &required);
        api<void (*)(void*, void*, void*)>("il2cpp_field_get_value")(layer, field(layer, "IsSceneLoaded"), &loaded);
        bool target = name == next || name == current;
        target_found |= target || loaded;
        if (target || required || loaded) {
            void* args[] = {layer};
            call(method(klass(list), "Add", 1), list, args);
            ++retained;
        }
        std::fprintf(stderr, "Scene residency layer=%s target=%d required=%d loaded=%d\n", name.c_str(), target,
                     required, loaded);
    }
    void* result = original;
    if (target_found)
        result = call(method(klass(list), "GetEnumerator", 0), list);
    if (klass(result) != klass(original))
        fail("scene enumeration ABI");
    std::fprintf(stderr, "Scene residency initial=%d retained=%u next=%s current=%s applied=%d\n", count, retained,
                 next.c_str(), current.c_str(), target_found);
    SceneObjects::release(list_held);
    SceneObjects::release(held);
    return result;
}
static void install(Managed::Lookup resolve, bool enabled) {
    if (!enabled)
        return;
    lookup = resolve;
    base = reinterpret_cast<uintptr_t>(api<void* (*)()>("il2cpp_init")) - 0x5bd45b4;
    const uint32_t code[] = { 0xd10143ff, 0xf9001bfe, 0xa9044ff4, 0xb00358d4 };
    auto original = Arm64Hook::install(base + 0x70f476c, code, reinterpret_cast<void*>(enumerate));
    if (!original)
        fail("scene enumeration code version");
    original_enumerator = reinterpret_cast<decltype(original_enumerator)>(original);
}
} // namespace SceneResidency
