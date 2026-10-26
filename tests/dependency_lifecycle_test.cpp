#include "../src/runtime/managed/terrain_dependencies.h"
#include <cassert>
#include <string>

namespace UnityMemory {
void compact_index() { assert(false); }
}

struct Node {
    void *bundle = nullptr;
    int count = 0;
    Node *items[2]{};
};
static Node resource, bundle, manager, list, first, second, instance, operation;
static std::map<uintptr_t, void *> roots;
static uintptr_t next_handle;
static std::vector<std::string> events;
static bool collection_done, memory_ready;
static void *identity(void *p) { return p; }
static void *object_class(void *) { return &manager; }
static void *method(void *, const char *name, int) { return const_cast<char *>(name); }
static void *next_method(void *, void **cursor) {
    if (*cursor)
        return nullptr;
    *cursor = &manager;
    return &manager;
}
static const char *method_name(void *) { return "Release"; }
static unsigned parameter_count(void *) { return 1; }
static bool generic(void *) { return false; }
static void *parameter(void *, unsigned index) {
    assert(index == 0);
    return &list;
}
static const char *class_name(void *) { return "AsyncOperationHandle"; }
static uintptr_t retain(void *object, bool pinned) {
    assert(object && !pinned);
    roots[++next_handle] = object;
    return next_handle;
}
static void free_handle(uintptr_t handle) {
    assert(roots.count(handle));
    auto object = roots.at(handle);
    if (object == &list)
        events.emplace_back("free-list");
    if (object == &manager)
        events.emplace_back("free-manager");
    roots.erase(handle);
}
static void *target(uintptr_t handle) { return roots.at(handle); }
static bool rooted(void *object) {
    for (auto &entry : roots)
        if (entry.second == object)
            return true;
    return false;
}
static void *invoke(void *entry, void *self, void **args, void **exception) {
    *exception = nullptr;
    if (entry == &manager) {
        assert(self == &manager && rooted(self) && rooted(&list));
        assert(args[0] == &first || args[0] == &second);
        events.emplace_back(args[0] == &first ? "release-first" : "release-second");
        return nullptr;
    }
    auto name = static_cast<const char *>(entry);
    if (!std::strcmp(name, "get_isDone")) {
        assert(self == &operation && rooted(self));
        return &collection_done;
    }
    if (!std::strcmp(name, "GetAssetBundle"))
        return static_cast<Node *>(self)->bundle;
    if (!std::strcmp(name, "get_Count"))
        return &static_cast<Node *>(self)->count;
    if (!std::strcmp(name, "get_Item")) {
        const auto index = *static_cast<int *>(args[0]);
        assert(index >= 0 && index < static_cast<Node *>(self)->count);
        return static_cast<Node *>(self)->items[index];
    }
    assert(false);
    return nullptr;
}
static void *lookup(const char *name) {
#define API(symbol, fn)                                                                                                \
    if (!std::strcmp(name, symbol))                                                                                    \
    return reinterpret_cast<void *>(fn)
    API("il2cpp_object_get_class", object_class);
    API("il2cpp_class_get_method_from_name", method);
    API("il2cpp_runtime_invoke", invoke);
    API("il2cpp_gchandle_new", retain);
    API("il2cpp_gchandle_new_weakref", retain);
    API("il2cpp_gchandle_free", free_handle);
    API("il2cpp_gchandle_get_target", target);
    API("il2cpp_object_unbox", identity);
    API("il2cpp_class_get_methods", next_method);
    API("il2cpp_method_get_name", method_name);
    API("il2cpp_method_get_param_count", parameter_count);
    API("il2cpp_method_is_generic", generic);
    API("il2cpp_method_get_param", parameter);
    API("il2cpp_class_from_type", identity);
    API("il2cpp_class_get_name", class_name);
#undef API
    assert(false);
    return nullptr;
}
static bool destroy_requested;
static void unload(void *object, bool destroy, void *) {
    assert(object == &bundle);
    destroy_requested = destroy;
}
static void *unload_async(void *object, bool destroy, void *info) {
    unload(object, destroy, info);
    return &operation;
}
static void release_instance(void *, void *owner, void *object, void *) {
    assert(owner == &manager && object == &instance);
    assert(!InstanceDependencies::leases.count(object));
    events.emplace_back("release-instance");
}
static bool reclaim() {
    if (InstanceDependencies::collection)
        assert(rooted(&operation));
    events.emplace_back("reclaim");
    return memory_ready;
}
static bool load_step(void *, void *) {
    events.emplace_back("resume-load");
    return false;
}
static void prepare_collection() { assert(false); }
int main() {
    Managed::lookup = lookup;
    resource.bundle = &bundle;
    BundleRetirement::original_unload = unload;
    BundleRetirement::original_unload_async = unload_async;
    BundleRetirement::unload(&bundle, true, nullptr);
    assert(destroy_requested && roots.empty());
    BundleRetirement::mark_resource(&resource);
    BundleRetirement::mark_resource(&resource);
    assert(roots.size() == 1 && BundleRetirement::tracked.size() == 1);
    BundleRetirement::unload(&bundle, true, nullptr);
    assert(!destroy_requested && roots.empty() && BundleRetirement::tracked.empty());
    BundleRetirement::mark_resource(&resource);
    assert(BundleRetirement::unload_async(&bundle, true, nullptr) == &operation);
    assert(!destroy_requested && roots.empty());
    BundleRetirement::mark_resource(&resource);
    roots.at(BundleRetirement::tracked.at(&bundle)) = nullptr;
    BundleRetirement::unload(&bundle, true, nullptr);
    assert(destroy_requested && roots.empty() && BundleRetirement::tracked.empty());
    InstanceDependencies::original_release = release_instance;
    list.count = 2;
    list.items[0] = &first;
    list.items[1] = &second;
    for (bool retired : {false, true}) {
        events.clear();
        InstanceDependencies::leases.emplace(
            &instance, InstanceDependencies::Lease{retain(&list, false), retain(&manager, false), retired});
        InstanceDependencies::release(nullptr, &manager, &instance, nullptr);
        const std::vector<std::string> expected =
            retired ? std::vector<std::string>{"release-instance", "free-list", "free-manager"}
                    : std::vector<std::string>{"release-instance", "release-first", "release-second", "free-list",
                                               "free-manager"};
        assert(events == expected && roots.empty() && InstanceDependencies::leases.empty());
    }
    events.clear();
    InstanceDependencies::release(nullptr, &manager, &instance, nullptr);
    assert(events == std::vector<std::string>{"release-instance"} && roots.empty());
    events.clear();
    InstanceDependencies::enabled = true;
    InstanceDependencies::before_cleanup = reclaim;
    InstanceDependencies::original_load_step = load_step;
    InstanceDependencies::collection = retain(&operation, false);
    struct {
        char header[16]{};
        int state = 1;
        int padding{};
        void* current{};
    } routine;
    InstanceDependencies::poll(30);
    assert(InstanceDependencies::collection && rooted(&operation) && events.empty());
    assert(InstanceDependencies::load_step(&routine, nullptr));
    collection_done = true;
    InstanceDependencies::poll(60);
    assert(InstanceDependencies::collection && rooted(&operation));
    assert(events == std::vector<std::string>{"reclaim"});
    assert(InstanceDependencies::load_step(&routine, nullptr));
    memory_ready = true;
    InstanceDependencies::poll(90);
    assert(!InstanceDependencies::collection && roots.empty());
    assert(!InstanceDependencies::load_step(&routine, nullptr));
    InstanceDependencies::poll(120);
    assert(events == (std::vector<std::string>{"reclaim", "reclaim", "resume-load"}));
    events.clear();
    memory_ready = false;
    InstanceDependencies::collect_pending = true;
    InstanceDependencies::before_collection = prepare_collection;
    InstanceDependencies::poll(121);
    assert(InstanceDependencies::collect_pending && !InstanceDependencies::collection && roots.empty());
    assert(events == std::vector<std::string>{"reclaim"});
    assert(InstanceDependencies::load_step(&routine, nullptr));
    events.clear();
    InstanceDependencies::collect_pending = false;
    TerrainDependencies::memory_checkpoint = reclaim;
    assert(!TerrainDependencies::prepare_navigation());
    assert(events == std::vector<std::string>{"reclaim"} && roots.empty());
    events.clear();
    TerrainDependencies::navigation_collection = retain(&operation, false);
    collection_done = false;
    memory_ready = true;
    assert(!TerrainDependencies::prepare_navigation());
    assert(events.empty() && TerrainDependencies::navigation_collection && rooted(&operation));
    collection_done = true;
    memory_ready = false;
    assert(!TerrainDependencies::prepare_navigation());
    assert(events == std::vector<std::string>{"reclaim"});
    assert(TerrainDependencies::navigation_collection && rooted(&operation));
    memory_ready = true;
    assert(TerrainDependencies::prepare_navigation());
    assert(!TerrainDependencies::navigation_collection && roots.empty());
    assert(events == (std::vector<std::string>{"reclaim", "reclaim"}));
    std::puts("PASS registered bundle asset preservation, original async result, expired weak identity and ordered "
              "instance dependency/root release; completed collection keeps loading blocked until memory reclamation; navigation preflight defers acquisition and retains pending collection ownership");
}
