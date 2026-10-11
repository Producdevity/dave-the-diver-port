#pragma once
#include "arm64_hook.h"
#include "scene_objects.h"
#include <algorithm>
#include <map>
#include <mutex>
#include <vector>

namespace BundleRetirement {
inline void *dependency_hook(uintptr_t address, const uint32_t *code, void *target) {
    auto original = Arm64Hook::install(address, code, target);
    if (!original)
        Managed::fail("bundle retirement ABI");
    return original;
}
} // namespace BundleRetirement

namespace BundleRetirement {
using namespace SceneObjects;
inline bool enabled;
inline std::mutex mutex;
inline std::map<void *, uintptr_t> tracked;
inline void (*original_unload)(void *, bool, void *);
inline void *(*original_unload_async)(void *, bool, void *);
inline uintptr_t take(void *self) {
    uintptr_t weak = 0;
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto at = tracked.find(self);
        if (at != tracked.end()) {
            if (SceneObjects::target(at->second) == self)
                weak = at->second;
            else
                SceneObjects::release(at->second);
            tracked.erase(at);
        }
    }
    return weak;
}
inline void report(uintptr_t weak) {
    if (!weak)
        return;
    SceneObjects::release(weak);
}
inline void unload(void *self, bool destroy, void *info) {
    auto weak = take(self);
    original_unload(self, weak ? false : destroy, info);
    report(weak);
}
inline void *unload_async(void *self, bool destroy, void *info) {
    auto weak = take(self);
    auto operation = original_unload_async(self, weak ? false : destroy, info);
    report(weak);
    return operation;
}
inline void mark_resource(void *resource) {
    auto bundle = call(method(klass(resource), "GetAssetBundle", 0), resource);
    if (!bundle)
        fail("retired bundle result");
    std::lock_guard<std::mutex> lock(mutex);
    auto at = tracked.find(bundle);
    if (at != tracked.end()) {
        if (SceneObjects::target(at->second) == bundle)
            return;
        SceneObjects::release(at->second);
        tracked.erase(at);
    }
    auto weak = api<uintptr_t (*)(void *, bool)>("il2cpp_gchandle_new_weakref")(bundle, false);
    if (!weak)
        fail("retired bundle lifetime");
    tracked.emplace(bundle, weak);
}
inline void mark(void *handle, std::vector<void *> &visited, unsigned depth = 0) {
    if (depth > 32 || visited.size() > 2048)
        fail("retired bundle dependency depth");
    auto unbox = api<void *(*)(void *)>("il2cpp_object_unbox");
    auto boolean = [&](void *value) { return *static_cast<bool *>(unbox(value)); };
    if (!boolean(call(method(klass(handle), "IsValid", 0), unbox(handle))) ||
        !boolean(call(method(klass(handle), "get_IsDone", 0), unbox(handle))))
        fail("retired bundle pending handle");
    auto op = read(handle, "m_InternalOp");
    if (std::find(visited.begin(), visited.end(), op) != visited.end())
        return;
    visited.push_back(op);
    auto result = call(method(klass(handle), "get_Result", 0), unbox(handle));
    auto bundle_type =
        type("Unity.ResourceManager", "UnityEngine.ResourceManagement.ResourceProviders", "IAssetBundleResource");
    if (result && api<bool (*)(void *, void *)>("il2cpp_class_is_assignable_from")(bundle_type, klass(result))) {
        mark_resource(result);
        return;
    }
    auto get = method(klass(handle), "GetDependencies", 1);
    auto list_type = api<void *(*)(void *)>("il2cpp_class_from_type")(
        api<void *(*)(void *, unsigned)>("il2cpp_method_get_param")(get, 0));
    auto list = api<void *(*)(void *)>("il2cpp_object_new")(list_type);
    auto held = SceneObjects::retain(list);
    call(method(list_type, ".ctor", 0), list);
    void *args[] = {list};
    call(get, unbox(handle), args);
    auto count = *static_cast<int *>(unbox(call(method(list_type, "get_Count", 0), list)));
    if (count < 0 || count > 2048)
        fail("retired bundle dependency count");
    for (int i = 0; i < count; ++i) {
        void *index[] = {&i};
        mark(call(method(list_type, "get_Item", 1), list, index), visited, depth + 1);
    }
    SceneObjects::release(held);
}
inline void install(Managed::Lookup resolve) {
    lookup = resolve;
    auto base = reinterpret_cast<uintptr_t>(lookup("il2cpp_init")) - 0x5bd45b4;
    const uint32_t code[] = { 0xa9be57fe, 0xa9014ff4, 0xf000b234, 0x2a0103f3 };
    original_unload = reinterpret_cast<decltype(original_unload)>(
        dependency_hook(base + 0xc5dd6f4, code, reinterpret_cast<void *>(unload)));
    original_unload_async = reinterpret_cast<decltype(original_unload_async)>(
        dependency_hook(base + 0xc5dd7b8, code, reinterpret_cast<void *>(unload_async)));
    enabled = true;
}
} // namespace BundleRetirement
