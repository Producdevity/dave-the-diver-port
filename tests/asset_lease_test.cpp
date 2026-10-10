#include "../src/runtime/managed/asset_lease.h"
#include <cassert>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <sys/wait.h>

struct Class { const char* name; };
static Class addressables{"Addressables"}, object{"Object"}, string_type{"String"},
    handle_type{"AsyncOperationHandle"}, reflection_type{"MethodInfo"}, type_type{"Type"},
    gameobject{"GameObject"};
struct Method { const char* name; unsigned count; bool generic; Class* parameter; };
static Method candidates[] = {
    {"LoadAssetAsync", 1, false, &object}, {"LoadAssetAsync", 1, true, &string_type},
    {"LoadAssetAsync", 2, true, &object}, {"LoadAssetAsync", 1, true, &object},
    {"Release", 1, true, &handle_type}, {"Release", 1, false, &object},
    {"Release", 1, false, &handle_type},
};
static Method load{"LoadGameObject", 1, false, &object};
struct Node { Class* type; std::string key{}; bool done = false; bool failed = false; Node* payload = nullptr; };
struct Array { uintptr_t header[4]{}; void* values[1]{}; };
static Array types;
static Node reflected{&reflection_type}, inflated{&reflection_type}, converted{&handle_type}, prefab{&gameobject};
static std::vector<std::unique_ptr<Node>> nodes;
static std::map<uintptr_t, void*> roots;
static uintptr_t next_handle;
static unsigned inflations, loads, waits, releases;
static void* domain() { return &addressables; }
static void* assembly(void*, const char*) { return &addressables; }
static void* identity(void* p) { return p; }
static void* class_named(void*, const char*, const char* name) {
    for (auto p : {&addressables, &object, &string_type, &handle_type, &type_type, &gameobject})
        if (!std::strcmp(name, p->name)) return p;
    assert(false); return nullptr;
}
static void* object_class(void* p) { return static_cast<Node*>(p)->type; }
static void* find_method(void*, const char* name, int) { return const_cast<char*>(name); }
static void* next_method(void* owner, void** cursor) {
    assert(owner == &addressables);
    auto index = reinterpret_cast<uintptr_t>(*cursor);
    if (index == sizeof(candidates) / sizeof(candidates[0])) return nullptr;
    *cursor = reinterpret_cast<void*>(index + 1);
    return candidates + index;
}
static const char* method_name(void* p) { return static_cast<Method*>(p)->name; }
static unsigned parameter_count(void* p) { return static_cast<Method*>(p)->count; }
static bool generic(void* p) { return static_cast<Method*>(p)->generic; }
static void* parameter(void* p, unsigned i) { assert(i == 0); return static_cast<Method*>(p)->parameter; }
static const char* class_name(void* p) { return static_cast<Class*>(p)->name; }
static uintptr_t retain(void* p, bool pinned) { assert(p && !pinned); roots[++next_handle] = p; return next_handle; }
static void free_handle(uintptr_t h) { assert(roots.erase(h) == 1); }
static void* target(uintptr_t h) { auto i = roots.find(h); return i == roots.end() ? nullptr : i->second; }
static bool rooted(void* p) {
    for (auto& entry : roots) if (entry.second == p) return true;
    return false;
}
static void* reflection(void* m, void* owner) { assert(m == candidates + 3 && owner == &addressables); return &reflected; }
static void* array_new(void* type, uintptr_t n) { assert(type == &type_type && n == 1); return &types; }
static void barrier(void* owner, void** slot, void* p) {
    assert(owner == &types && slot == types.values && rooted(owner)); *slot = p;
}
static void* from_reflection(void* p) { assert(p == &inflated && rooted(p)); return &load; }
static void* string_new(const char* key) {
    nodes.push_back(std::make_unique<Node>(Node{&string_type, key})); return nodes.back().get();
}
static void* unbox(void* p) { return p == &converted ? converted.payload : p; }
static void* invoke(void* entry, void* self, void** args, void** exception) {
    *exception = nullptr;
    if (entry == &load) {
        auto key = static_cast<Node*>(args[0]); assert(rooted(key));
        nodes.push_back(std::make_unique<Node>(Node{&handle_type, key->key}));
        ++loads; return nodes.back().get();
    }
    if (entry == candidates + 6) {
        assert(!self && rooted(&converted));
        auto operation = static_cast<Node*>(args[0]); assert(rooted(operation));
        ++releases; return nullptr;
    }
    auto name = static_cast<const char*>(entry);
    if (!std::strcmp(name, "MakeGenericMethod")) {
        assert(self == &reflected && rooted(self) && args[0] == &types && rooted(args[0]));
        assert(types.values[0] == &gameobject); ++inflations; return &inflated;
    }
    if (!std::strcmp(name, "op_Implicit")) {
        assert(!self && rooted(args[0])); converted.payload = static_cast<Node*>(args[0]); return &converted;
    }
    auto operation = static_cast<Node*>(self); assert(rooted(operation));
    if (!std::strcmp(name, "get_IsDone")) return &operation->done;
    if (!std::strcmp(name, "get_Result")) {
        assert(operation->done); return operation->failed ? nullptr : &prefab;
    }
    if (!std::strcmp(name, "WaitForCompletion")) {
        ++waits; operation->done = true; return operation->failed ? nullptr : &prefab;
    }
    assert(false); return nullptr;
}
static void* lookup(const char* name) {
#define API(symbol, fn) if (!std::strcmp(name, symbol)) return reinterpret_cast<void*>(fn)
    API("il2cpp_domain_get", domain);
    API("il2cpp_domain_assembly_open", assembly);
    API("il2cpp_assembly_get_image", identity);
    API("il2cpp_class_from_name", class_named);
    API("il2cpp_object_get_class", object_class);
    API("il2cpp_class_get_method_from_name", find_method);
    API("il2cpp_class_get_methods", next_method);
    API("il2cpp_method_get_name", method_name);
    API("il2cpp_method_get_param_count", parameter_count);
    API("il2cpp_method_is_generic", generic);
    API("il2cpp_method_get_param", parameter);
    API("il2cpp_class_from_type", identity);
    API("il2cpp_class_get_name", class_name);
    API("il2cpp_method_get_object", reflection);
    API("il2cpp_array_new", array_new);
    API("il2cpp_class_get_type", identity);
    API("il2cpp_type_get_object", identity);
    API("il2cpp_gc_wbarrier_set_field", barrier);
    API("il2cpp_method_get_from_reflection", from_reflection);
    API("il2cpp_string_new", string_new);
    API("il2cpp_object_unbox", unbox);
    API("il2cpp_gchandle_new", retain);
    API("il2cpp_gchandle_free", free_handle);
    API("il2cpp_gchandle_get_target", target);
    API("il2cpp_runtime_invoke", invoke);
#undef API
    assert(false); return nullptr;
}
int main() {
    Managed::lookup = lookup;
    auto first = AssetLeases::begin("first.prefab");
    auto second = AssetLeases::begin("second.prefab");
    assert(inflations == 1 && loads == 2 && roots.size() == 2);
    assert(static_cast<Node*>(target(first))->key == "first.prefab");
    assert(static_cast<Node*>(target(second))->key == "second.prefab");
    for (unsigned i = 0; i < 8; ++i) assert(!AssetLeases::ready(first));
    assert(waits == 0);
    AssetLeases::release(second);
    AssetLeases::release(second);
    assert(second == 0 && releases == 1 && roots.size() == 1 && waits == 0);
    for (unsigned invalid = 0; invalid < 4; ++invalid) {
        auto child = fork(); assert(child >= 0);
        if (!child) {
            if (invalid == 0) AssetLeases::ready(next_handle + 100);
            if (invalid == 1) AssetLeases::begin("");
            if (invalid == 2) AssetLeases::result(first);
            if (invalid == 3) {
                auto p = static_cast<Node*>(target(first)); p->done = p->failed = true;
                AssetLeases::result(first);
            }
            _exit(1);
        }
        int status; assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 91);
    }
    static_cast<Node*>(target(first))->done = true;
    assert(AssetLeases::ready(first) && AssetLeases::result(first) == &prefab && waits == 0);
    AssetLeases::release(first);
    auto fallback = AssetLeases::begin("fallback.prefab");
    assert(AssetLeases::wait(fallback) == &prefab && waits == 1 && inflations == 1);
    AssetLeases::release(fallback);
    assert(roots.empty() && releases == 3);
    std::puts("PASS async asset polling, cancellation, overloads, GC roots, failure guards and fallback");
}
