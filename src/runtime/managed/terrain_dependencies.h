#pragma once
#include "instance_dependencies.h"
#include "scene_window.h"
namespace TerrainDependencies {
using namespace SceneObjects;
struct Lease {
    int scene;
    uintptr_t scene_object;
    std::vector<uintptr_t> bundles;
};
inline bool collect_pending;
inline bool (*memory_checkpoint)();
inline std::vector<Lease> leases;
inline unsigned long (*available_kib)();
inline bool deferred_logged;
inline unsigned long available() { return available_kib ? available_kib() : 0; }
inline void *unbox(void *o) { return AssetLeases::unbox(o); }
inline bool boolean(void *o) { return *static_cast<bool *>(unbox(o)); }
// Released terrain sources are freed only by a full collection plus UnloadUnusedAssets, a 4-5 s
// main-thread pass over the compressed heap on the Miyoo Flip. In gameplay with this much headroom
// they wait for memory to run lower or for the next scene change, which collects anyway.
inline constexpr unsigned long defer_minimum_kib = 112UL * 1024;
inline bool defer_collection(const char *where) {
    auto loader = SceneWindow::scene_loader();
    if (!loader || boolean(call(method(klass(loader), "get_IsChangingScene", 0), loader)))
        return false;
    const auto value = available();
    if (value < defer_minimum_kib)
        return false;
    if (!deferred_logged)
        std::fprintf(stderr, "Terrain dependency collection deferred where=%s available_kib=%lu leases=%zu\n", where,
                     value, leases.size());
    deferred_logged = true;
    return true;
}
inline void inspect(void *handle, void *bundle_type, void *manager, std::vector<uintptr_t> &bundles,
                    std::vector<void *> &visited, unsigned depth = 0) {
    if (depth > 32 || visited.size() > 2048)
        fail("terrain dependency depth");
    if (!boolean(call(method(klass(handle), "IsValid", 0), unbox(handle))))
        fail("terrain invalid dependency");
    auto op = read(handle, "m_InternalOp");
    if (std::find(visited.begin(), visited.end(), op) != visited.end())
        return;
    visited.push_back(op);
    if (!boolean(call(method(klass(handle), "get_IsDone", 0), unbox(handle))))
        fail("terrain incomplete dependency");
    auto result = call(method(klass(handle), "get_Result", 0), unbox(handle));
    if (result && api<bool (*)(void *, void *)>("il2cpp_class_is_assignable_from")(bundle_type, klass(result))) {
        BundleRetirement::mark_resource(result);
        bundles.push_back(SceneObjects::retain(handle));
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
        fail("terrain dependency count");
    for (int i = 0; i < count; ++i) {
        void *index[] = {&i};
        inspect(call(method(list_type, "get_Item", 1), list, index), bundle_type, manager, bundles, visited, depth + 1);
    }
    SceneObjects::release(held);
}
inline void acquire() {
    initialize();
    auto owner = type("Assembly-CSharp", "", "AddressableAssetsLoader");
    auto f = api<void *(*)(void *, const char *)>("il2cpp_class_get_field_from_name")(owner, "m_ManagedHandles");
    if (!f)
        fail("terrain cache field");
    void *cache = nullptr;
    api<void (*)(void *, void *)>("il2cpp_field_static_get_value")(f, &cache);
    auto keys = call(method(owner, "GetAllManagedKeys", 0), nullptr);
    auto keys_held = SceneObjects::retain(keys);
    auto iterator = call(method(klass(keys), "GetEnumerator", 0), keys);
    auto iterator_held = SceneObjects::retain(iterator);
    auto k = klass(iterator);
    void *self = api<bool (*)(void *)>("il2cpp_class_is_valuetype")(k) ? unbox(iterator) : iterator;
    std::vector<uintptr_t> selected;
    while (boolean(call(method(k, "MoveNext", 0), self))) {
        auto key = call(method(k, "get_Current", 0), self);
        auto name = SceneResidency::text(key);
        if (name.size() > 8 && name.compare(name.size() - 8, 8, "_Terrain") == 0)
            selected.push_back(SceneObjects::retain(key));
    }
    SceneObjects::release(iterator_held);
    SceneObjects::release(keys_held);
    auto scenes = type("UnityEngine.CoreModule", "UnityEngine.SceneManagement", "SceneManager");
    auto bundle_type =
        type("Unity.ResourceManager", "UnityEngine.ResourceManagement.ResourceProviders", "IAssetBundleResource");
    auto manager = call(method(AssetLeases::addressables(), "get_ResourceManager", 0), nullptr);
    for (auto key_held : selected) {
        auto key = SceneObjects::target(key_held);
        auto name = SceneResidency::text(key);
        auto scene_name = name.substr(0, name.size() - 8);
        void *args[] = {api<void *(*)(const char *)>("il2cpp_string_new")(scene_name.c_str())};
        auto scene = call(method(scenes, "GetSceneByName", 1), nullptr, args);
        if (!boolean(call(method(klass(scene), "get_isLoaded", 0), unbox(scene)))) {
            SceneObjects::release(key_held);
            continue;
        }
        int scene_id = *static_cast<int *>(unbox(call(method(klass(scene), "get_handle", 0), unbox(scene))));
        void *key_args[] = {key};
        auto handle = call(method(klass(cache), "get_Item", 1), cache, key_args);
        auto handle_held = SceneObjects::retain(handle);
        Lease lease{scene_id, SceneObjects::retain(scene), {}};
        std::vector<void *> visited;
        inspect(handle, bundle_type, manager, lease.bundles, visited);
        if (lease.bundles.empty())
            fail("terrain dependencies contain no bundles");
        call(method(owner, "ReleaseManaged", 1), nullptr, key_args);
        leases.push_back(std::move(lease));
        collect_pending = true;
        SceneObjects::release(handle_held);
        SceneObjects::release(key_held);
    }
}
inline void before_canvas_collection() {
    acquire();
    collect_pending = false;
}
inline uintptr_t navigation_collection, poll_collection;
inline bool prepare_navigation() {
    if (navigation_collection) {
        auto operation = SceneObjects::target(navigation_collection);
        if (!boolean(call(method(klass(operation), "get_isDone", 0), operation)))
            return false;
        if (memory_checkpoint && !memory_checkpoint())
            return false;
        SceneObjects::release(navigation_collection);
        navigation_collection = 0;
        std::fprintf(stderr, "Terrain dependency collection complete where=navigation available_kib=%lu\n", available());
        return true;
    }
    if (memory_checkpoint && !memory_checkpoint())
        return false;
    acquire();
    if (!collect_pending || defer_collection("navigation"))
        return true;
    collect_pending = false;
    deferred_logged = false;
    std::fprintf(stderr, "Terrain dependency collection starts where=navigation available_kib=%lu\n", available());
    api<void (*)(int)>("il2cpp_gc_collect")(0);
    navigation_collection = SceneObjects::retain(
        call(method(type("UnityEngine.CoreModule", "UnityEngine", "Resources"), "UnloadUnusedAssets", 0), nullptr));
    if (!navigation_collection)
        fail("terrain navigation collection");
    return false;
}
inline void install() {
    SceneWindow::before_navigation = prepare_navigation;
    InstanceDependencies::before_collection = before_canvas_collection;
    InstanceDependencies::before_load = prepare_navigation;
}
inline void poll(unsigned frame) {
    if (frame % 30)
        return;
    if (SceneResidency::initial_cache && !SceneWindow::pending) {
        auto loader = SceneWindow::scene_loader();
        if (loader && !boolean(call(method(klass(loader), "get_IsChangingScene", 0), loader))) {
            auto source = SceneObjects::target(SceneResidency::initial_cache);
            auto count = *static_cast<int *>(unbox(call(method(klass(source), "get_Count", 0), source)));
            if (count < 1 || count > 64)
                fail("terrain scene count");
            uint64_t mask = 0;
            for (int i = 0; i < count; ++i) {
                void *args[] = {&i};
                auto layer = call(method(klass(source), "get_Item", 1), source, args);
                if (SceneWindow::loaded(layer))
                    mask |= uint64_t(1) << i;
            }
            static unsigned generation = 0;
            static uint64_t previous = 0;
            if (generation != SceneResidency::cache_generation || previous != mask) {
                acquire();
                generation = SceneResidency::cache_generation;
                previous = mask;
            }
        }
    }
    if (poll_collection && boolean(call(method(klass(SceneObjects::target(poll_collection)), "get_isDone", 0),
                                        SceneObjects::target(poll_collection)))) {
        SceneObjects::release(poll_collection);
        poll_collection = 0;
        std::fprintf(stderr, "Terrain dependency collection complete frame=%u available_kib=%lu\n", frame, available());
    }
    if (collect_pending && !poll_collection && !defer_collection("poll")) {
        collect_pending = false;
        deferred_logged = false;
        std::fprintf(stderr, "Terrain dependency collection starts where=poll frame=%u available_kib=%lu leases=%zu\n",
                     frame, available(), leases.size());
        api<void (*)(int)>("il2cpp_gc_collect")(0);
        poll_collection = SceneObjects::retain(
            call(method(type("UnityEngine.CoreModule", "UnityEngine", "Resources"), "UnloadUnusedAssets", 0), nullptr));
    }
    if (leases.empty())
        return;
    for (auto it = leases.begin(); it != leases.end();) {
        auto scene = SceneObjects::target(it->scene_object);
        if (boolean(call(method(klass(scene), "IsValid", 0), unbox(scene))) &&
            boolean(call(method(klass(scene), "get_isLoaded", 0), unbox(scene)))) {
            ++it;
            continue;
        }
        for (auto held : it->bundles)
            SceneObjects::release(held);
        SceneObjects::release(it->scene_object);
        it = leases.erase(it);
    }
}
} // namespace TerrainDependencies
