#pragma once
#include "../memory/unity.h"
#include "asset_lease.h"
#include "bundle_retirement.h"
namespace InstanceDependencies {
using namespace SceneObjects;
inline thread_local void *executing;
inline void (*original_execute)(void *, void *);
inline void *(*original_provide)(void *, void *, void *, void *, void *);
inline void (*original_release)(void *, void *, void *, void *);
struct Lease {
    uintptr_t dependencies, manager;
    bool retired;
};
inline std::map<void *, Lease> leases;
inline bool enabled, collect_pending;
inline uintptr_t base;
inline void (*before_collection)();
inline bool (*before_load)();
inline bool (*before_cleanup)();
inline uintptr_t collection;
inline void *unbox(void *value) { return api<void *(*)(void *)>("il2cpp_object_unbox")(value); }
inline void *completed_method(void *manager) {
    static void *result;
    if (result)
        return result;
    auto k = klass(manager);
    void *cursor = nullptr;
    void *definition = nullptr;
    while (auto m = api<void *(*)(void *, void **)>("il2cpp_class_get_methods")(k, &cursor)) {
        if (!std::strcmp(api<const char *(*)(void *)>("il2cpp_method_get_name")(m), "CreateCompletedOperation") &&
            api<unsigned (*)(void *)>("il2cpp_method_get_param_count")(m) == 2 &&
            api<bool (*)(void *)>("il2cpp_method_is_generic")(m)) {
            if (definition)
                fail("ambiguous completed operation");
            definition = m;
        }
    }
    if (!definition)
        fail("completed operation definition");
    auto reflection = api<void *(*)(void *, void *)>("il2cpp_method_get_object")(definition, k);
    AssetLeases::Root reflection_root(reflection);
    auto parameters = api<void *(*)(void *, uintptr_t)>("il2cpp_array_new")(type("mscorlib", "System", "Type"), 1);
    AssetLeases::Root parameters_root(parameters);
    arraySet(parameters, 0, boxedType(gameobject_type));
    void *args[] = {parameters};
    auto inflated = call(method(klass(reflection), "MakeGenericMethod", 1), reflection, args);
    AssetLeases::Root inflated_root(inflated);
    result = api<void *(*)(void *)>("il2cpp_method_get_from_reflection")(inflated);
    if (!result)
        fail("completed operation metadata");
    return result;
}
inline void release_handle(void *manager, void *handle) {
    void *args[] = {unbox(handle)};
    call(signature(klass(manager), "Release", {"AsyncOperationHandle"}), manager, args);
}
inline void execute(void *self, void *info) {
    auto previous = executing;
    executing = self;
    original_execute(self, info);
    executing = previous;
}
inline void *provide(void *self, void *manager, void *prefab, void *parameters, void *info) {
    auto result = original_provide(self, manager, prefab, parameters, info);
    if (!result || !executing)
        return result;
    initialize();
    auto name = call(method(object_type, "get_name", 0), result);
    auto text = api<const uint16_t *(*)(void *)>("il2cpp_string_chars")(name);
    auto n = api<int (*)(void *)>("il2cpp_string_length")(name);

    std::string label;
    for (int i = 0; i < n; ++i)
        label.push_back(text[i] < 128 ? char(text[i]) : '?');
    const bool canvas = label == "MainCanvas(Clone)";

    if (leases.count(result))
        fail("duplicate instance lease");
    auto dependency_field = field(executing, "m_dependency");
    auto offset = api<size_t (*)(void *)>("il2cpp_field_get_offset")(dependency_field);
    auto dependency_type = api<void *(*)(void *)>("il2cpp_class_from_type")(
        api<void *(*)(void *)>("il2cpp_field_get_type")(dependency_field));
    if (offset != 0x98 || std::memcmp(static_cast<char *>(executing) + offset, prefab, 24))
        fail("instance dependency identity");
    auto boxed = api<void *(*)(void *, void *)>("il2cpp_value_box")(dependency_type, prefab);
    auto held = SceneObjects::retain(boxed);
    auto get = method(dependency_type, "GetDependencies", 1);
    auto list_type = api<void *(*)(void *)>("il2cpp_class_from_type")(
        api<void *(*)(void *, unsigned)>("il2cpp_method_get_param")(get, 0));
    auto list = api<void *(*)(void *)>("il2cpp_object_new")(list_type);
    auto list_held = SceneObjects::retain(list);
    call(method(list_type, ".ctor", 0), list);
    void *list_args[] = {list};
    call(get, unbox(boxed), list_args);
    auto count = *static_cast<int *>(unbox(call(method(list_type, "get_Count", 0), list)));
    if (count < 0 || count > 256)
        fail("instance dependency count");
    if (!count) {
        SceneObjects::release(list_held);
        SceneObjects::release(held);
        return result;
    }
    const bool retire = canvas;
    for (int i = 0; i < count; ++i) {
        void *args[] = {&i};
        auto handle = call(method(list_type, "get_Item", 1), list, args);
        void *acquire_args[] = {unbox(handle)};
        if (retire) {
            std::vector<void *> visited;
            BundleRetirement::mark(handle, visited);
        } else
            call(signature(klass(manager), "Acquire", {"AsyncOperationHandle"}), manager, acquire_args);
    }
    void *empty_args[] = {nullptr, nullptr};
    auto replacement = call(completed_method(manager), manager, empty_args);
    auto replacement_held = SceneObjects::retain(replacement);
    if (klass(replacement) != dependency_type)
        fail("instance replacement type");
    auto dictionary = read(self, "m_InstanceObjectToPrefabHandle");
    void *dictionary_args[] = {result, unbox(replacement)};
    call(method(klass(dictionary), "set_Item", 2), dictionary, dictionary_args);
    api<void (*)(void *, void *, void *)>("il2cpp_field_set_value")(executing, dependency_field, unbox(replacement));
    leases.emplace(result, Lease{list_held, SceneObjects::retain(manager), retire});
    void *conversion_args[] = {unbox(boxed)};
    auto converted = call(method(dependency_type, "op_Implicit", 1), nullptr, conversion_args);
    release_handle(manager, converted);
    SceneObjects::release(held);
    SceneObjects::release(replacement_held);
    if (canvas)
        collect_pending = true;
    return result;
}
inline void release(void *self, void *manager, void *instance, void *info) {
    auto found = leases.find(instance);
    if (found == leases.end()) {
        original_release(self, manager, instance, info);
        return;
    }
    auto lease = found->second;
    leases.erase(found);
    if (SceneObjects::target(lease.manager) != manager)
        fail("instance manager identity");
    original_release(self, manager, instance, info);
    auto list = SceneObjects::target(lease.dependencies);
    auto k = klass(list);
    auto count = *static_cast<int *>(unbox(call(method(k, "get_Count", 0), list)));
    if (!lease.retired)
        for (int i = 0; i < count; ++i) {
            void *args[] = {&i};
            auto handle = call(method(k, "get_Item", 1), list, args);
            release_handle(manager, handle);
        }
    SceneObjects::release(lease.dependencies);
    SceneObjects::release(lease.manager);
}
inline bool (*original_load_step)(void *, void *);
inline bool load_step(void *self, void *info) {
    if (*reinterpret_cast<int *>(static_cast<char *>(self) + 0x10) == 0) {
        if (before_load && !before_load())
            return true;
        UnityMemory::compact_index();
    }
    if (*reinterpret_cast<int *>(static_cast<char *>(self) + 0x10) == 1 && (collect_pending || collection)) {
        if (*reinterpret_cast<void **>(static_cast<char *>(self) + 0x18))
            fail("canvas load yield state");
        return true;
    }
    return original_load_step(self, info);
}
inline void poll(unsigned frame) {
    if (!enabled || (frame % 30 && !collect_pending))
        return;

    if (collection) {
        auto operation = SceneObjects::target(collection);
        if (*static_cast<bool *>(unbox(call(method(klass(operation), "get_isDone", 0), operation)))) {
            if (before_cleanup && !before_cleanup())
                return;
            SceneObjects::release(collection);
            collection = 0;
        }
    }
    if (!collect_pending || collection)
        return;
    if (before_cleanup && !before_cleanup())
        return;
    if (before_collection)
        before_collection();
    if (before_cleanup && !before_cleanup())
        return;
    collect_pending = false;
    auto resources = type("UnityEngine.CoreModule", "UnityEngine", "Resources");

    collection = SceneObjects::retain(call(method(resources, "UnloadUnusedAssets", 0), nullptr));
    if (!collection)
        fail("instance unused asset collection");
}
inline void install(Managed::Lookup resolve) {
    lookup = resolve;
    base = reinterpret_cast<uintptr_t>(lookup("il2cpp_init")) - 0x5bd45b4;
    BundleRetirement::install(resolve);
    const uint32_t execute_code[] = {0xd10343ff, 0xf90053fe, 0xa90b57f6, 0xa90c4ff4};
    const uint32_t provide_code[] = {0xd10183ff, 0xf90013fe, 0xa9035ff8, 0xa90457f6};
    const uint32_t release_code[] = { 0xd10103ff, 0xa90257fe, 0xa9034ff4, 0x9000bbb5 };
    original_execute = reinterpret_cast<decltype(original_execute)>(
        BundleRetirement::dependency_hook(base + 0xc49ec0c, execute_code, reinterpret_cast<void *>(execute)));
    original_provide = reinterpret_cast<decltype(original_provide)>(
        BundleRetirement::dependency_hook(base + 0xc4ae7f8, provide_code, reinterpret_cast<void *>(provide)));
    original_release = reinterpret_cast<decltype(original_release)>(
        BundleRetirement::dependency_hook(base + 0xc4ae8d4, release_code, reinterpret_cast<void *>(release)));
    {
        const uint32_t load_code[] = { 0xd10183ff, 0xa90457fe, 0xa9054ff4, 0x90036cb4 };
        original_load_step = reinterpret_cast<decltype(original_load_step)>(
            BundleRetirement::dependency_hook(base + 0x6e7773c, load_code, reinterpret_cast<void *>(load_step)));
    }
    enabled = true;
}
} // namespace InstanceDependencies
