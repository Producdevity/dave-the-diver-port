#pragma once
#include "arm64_hook.h"
#include "fish_bindings.h"
#include "terrain_dependencies.h"
#include <chrono>
namespace FishResidency {
using namespace SceneObjects;
using Spec = FishBindings::Spec;
inline std::vector<Spec> specs;
inline std::map<std::string, std::vector<const Spec *>> paths;
inline void *transform_type;
inline void initialize() {
    SceneObjects::initialize();
    if (!transform_type)
        transform_type = type("UnityEngine.CoreModule", "UnityEngine", "Transform");
}
inline void *transform(void *object) { return call(method(component_type, "get_transform", 0), object); }
inline void release_root(uintptr_t &held) {
    if (held)
        SceneObjects::release(held);
    held = 0;
}
struct State {
    uintptr_t weak;
    std::vector<const Spec *> specs;
    std::map<const Spec *, uintptr_t> leases, templates;
    std::map<void *, uintptr_t> bundles;
    uintptr_t prepared_selection{};
    const Spec *prepared_spec{};
};
inline bool release_templates = true, template_collection_pending, asynchronous_prefetch;
static struct {
    void *self;
    const Spec *spec;
    uintptr_t lease;
} prefetch;
static uintptr_t template_collection;
static unsigned template_loads, template_reuses, template_releases;
static bool alive(void *object) {
    if (!object)
        return false;
    initialize();
    void *args[] = {object};
    return *static_cast<bool *>(
        AssetLeases::unbox(call(method(object_type, "op_Implicit", 1), nullptr, args)));
}
static void release_bundle(uintptr_t held) {
    auto handle = SceneObjects::target(held);
    void *args[] = {AssetLeases::unbox(handle)};
    if (!BundleRetirement::enabled)
        call(signature(AssetLeases::addressables(), "Release", {"AsyncOperationHandle"}), nullptr, args);
    release_root(held);
}
static void retain_bundles(State &state, uintptr_t lease) {
    auto handle = SceneObjects::target(lease);
    auto bundle_type = type("Unity.ResourceManager", "UnityEngine.ResourceManagement.ResourceProviders",
                            "IAssetBundleResource");
    auto manager = call(method(AssetLeases::addressables(), "get_ResourceManager", 0), nullptr);
    std::vector<uintptr_t> bundles;
    std::vector<void *> visited;
    TerrainDependencies::inspect(handle, bundle_type, manager, bundles, visited);
    if (bundles.empty())
        fail("fish template bundle dependencies");
    for (auto held : bundles) {
        auto op = read(SceneObjects::target(held), "m_InternalOp");
        if (!state.bundles.emplace(op, held).second)
            release_bundle(held);
    }
}
static std::map<void *, State> states;
static bool enabled, retain_active_leases;
inline bool (*loading_memory_checkpoint)();
inline bool (*loading_checkpoint_allowed)(bool, unsigned long);
static bool checkpoint_active;
static unsigned long available_memory() {
    unsigned long available = 0;
    char line[160];
    if (auto file = std::fopen("/proc/meminfo", "r")) {
        while (std::fgets(line, sizeof line, file))
            if (std::sscanf(line, "MemAvailable: %lu kB", &available) == 1)
                break;
        std::fclose(file);
    }
    return available;
}
static bool changing_scene() {
    if (auto loader = SceneWindow::scene_loader()) {
        auto value = call(method(klass(loader), "get_IsChangingScene", 0), loader);
        return *static_cast<bool *>(AssetLeases::unbox(value));
    }
    return true;
}
static void checkpoint(const Spec &spec, const char *phase) {
    if (!loading_memory_checkpoint || checkpoint_active)
        return;
    auto before = available_memory();
    if (before == 0 || before >= 160UL * 1024)
        return;
    const bool changing = changing_scene();
    if (loading_checkpoint_allowed ? !loading_checkpoint_allowed(changing, before) : !changing)
        return;
    checkpoint_active = true;
    const auto started = std::chrono::steady_clock::now();
    const bool reclaimed = loading_memory_checkpoint();
    checkpoint_active = false;
    std::fprintf(
        stderr,
        "Fish loading checkpoint phase=%s before_kib=%lu after_kib=%lu reclaimed=%d pause_ms=%.3f asset=%s\n",
        phase, before, available_memory(), reclaimed,
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count(),
        spec.asset.c_str());
}
static void (*original_awake)(void *, void *);
static void *(*original_first)(void *, void *);
static void *(*original_random)(void *, void *);
static void (*original_instance)(void *, void *, void *, bool, void *);
static std::string name(void *object) {
    auto text = call(method(object_type, "get_name", 0), object);
    auto n = api<int (*)(void *)>("il2cpp_string_length")(text);
    auto chars = api<const uint16_t *(*)(void *)>("il2cpp_string_chars")(text);
    std::string result;
    for (int i = 0; i < n; ++i) {
        if (chars[i] > 127)
            return {};
        result += char(chars[i]);
    }
    return result;
}
static State *bind(void *self) {
    auto existing = states.find(self);
    if (existing != states.end()) {
        if (SceneObjects::target(existing->second.weak) != self)
            fail("fish allocator identity");
        return &existing->second;
    }
    initialize();
    std::string path;
    auto tr = transform(self);
    for (unsigned depth = 0; tr && depth < 64; ++depth) {
        auto part = name(tr);
        if (part.empty())
            return nullptr;
        if (part.size() >= 7 && part.compare(part.size() - 7, 7, "(Clone)") == 0)
            part.resize(part.size() - 7);
        path = part + (path.empty() ? "" : "/" + path);
        std::vector<const Spec *> found;
        if (auto at = paths.find(path); at != paths.end())
            found = at->second;
        if (!found.empty()) {
            if (api<size_t (*)(void *)>("il2cpp_field_get_offset")(field(self, "FishPrefabOrGroup")) != 0x58)
                fail("fish prefab layout");
            auto weak = api<uintptr_t (*)(void *, bool)>("il2cpp_gchandle_new_weakref")(self, false);
            auto at = states.emplace(self, State{weak, std::move(found), {}, {}, {}}).first;
            return &at->second;
        }
        tr = call(method(transform_type, "get_parent", 0), tr);
    }
    return nullptr;
}
static int randomKind(void *self) {
    return *reinterpret_cast<unsigned char *>(static_cast<char *>(self) + 0x41) ? 2 : 1;
}
static void *list(void *self, int kind) {
    auto group = read(self, kind == 1 ? "FishPrefabOrGroups" : "FishPrefabOrGroupsForSwitch");
    return group ? read(group, "list") : nullptr;
}
static void *selector(void *self, int kind, int index) {
    auto values = list(self, kind);
    if (!values)
        fail("fish selector list");
    auto count = *reinterpret_cast<int *>(static_cast<char *>(values) + 24);
    auto items = read(values, "_items");
    if (index < 0 || index >= count || size_t(index) >= length(items))
        fail("fish selector index");
    auto selected = entries(items)[index];
    if (!selected)
        fail("fish selector entry");
    return selected;
}
static void *ensure(void *self, State &state, const Spec &spec, const char *cause) {
    auto owner = spec.kind ? selector(self, spec.kind, spec.index) : self;
    const char *field_name = spec.kind ? "data" : "FishPrefabOrGroup";
    if (auto prefab = read(owner, field_name))
        return prefab;
    if (state.leases.count(&spec))
        fail("fish lease without prefab");
    if (release_templates) {
        auto found = state.templates.find(&spec);
        if (found != state.templates.end()) {
            auto prefab = SceneObjects::target(found->second);
            if (alive(prefab)) {
                set(owner, field_name, prefab);
                ++template_reuses;
                return prefab;
            }
            release_root(found->second);
            state.templates.erase(found);
        }
    }
    checkpoint(spec, "before-load");
    uintptr_t lease = 0;
    if (prefetch.lease && prefetch.self == self && prefetch.spec == &spec) {
        lease = prefetch.lease;
        prefetch = {};
        if (!AssetLeases::ready(lease))
            AssetLeases::wait(lease);
    } else {
        lease = AssetLeases::begin(spec.asset.c_str());
        AssetLeases::wait(lease);
    }
    if (!lease)
        fail("fish asset lease");
    state.leases.emplace(&spec, lease);
    auto handle = SceneObjects::target(lease);
    auto prefab = call(method(klass(handle), "get_Result", 0), AssetLeases::unbox(handle));
    if (!prefab)
        fail("fish prefab result");
    if (release_templates) {
        retain_bundles(state, lease);
        state.templates.emplace(
            &spec, api<uintptr_t (*)(void *, bool)>("il2cpp_gchandle_new_weakref")(prefab, false));
        ++template_loads;
    }
    set(owner, field_name, prefab);
    checkpoint(spec, "after-bind");
    return prefab;
}
static void *ensureDefault(void *self, const char *cause) {
    if (auto prefab = read(self, "FishPrefabOrGroup"))
        return prefab;
    if (auto state = bind(self))
        for (auto spec : state->specs)
            if (!spec->kind)
                return ensure(self, *state, *spec, cause);
    return nullptr;
}
static void awake(void *self, void *info) {
    bind(self);
    original_awake(self, info);
}
static void *first(void *self, void *info) {
    if (*reinterpret_cast<int *>(static_cast<char *>(self) + 0x20) == 0)
        ensureDefault(self, "query");
    else if (auto state = bind(self)) {
        int kind = randomKind(self);
        auto values = list(self, kind);
        int count = values ? *reinterpret_cast<int *>(static_cast<char *>(values) + 24) : 0;
        for (int i = 0; i < count; ++i) {
            if (read(selector(self, kind, i), "data"))
                break;
            bool restored = false;
            for (auto spec : state->specs)
                if (spec->kind == kind && spec->index == i) {
                    ensure(self, *state, *spec, "query");
                    restored = true;
                    break;
                }
            if (restored)
                break;
        }
    }
    return original_first(self, info);
}
static void *random(void *self, void *info) {
    auto at = states.find(self);
    if (at != states.end() && at->second.prepared_selection) {
        auto &state = at->second;
        auto selected = SceneObjects::target(state.prepared_selection);
        auto spec = state.prepared_spec;
        if (!selected)
            fail("prepared fish selection lifetime");
        if (!read(selected, "data") && spec)
            ensure(self, state, *spec, "prepared-random");
        release_root(state.prepared_selection);
        state.prepared_spec = nullptr;
        return selected;
    }
    auto selected = original_random(self, info);
    if (!selected || read(selected, "data"))
        return selected;
    if (auto state = bind(self))
        for (auto spec : state->specs)
            if (spec->kind == randomKind(self) && selector(self, spec->kind, spec->index) == selected) {
                ensure(self, *state, *spec, "random");
                break;
            }
    return selected;
}
static void instance(void *self, void *prefab, void *arg, bool flag, void *info) {
    if (!prefab) {
        auto values = list(self, randomKind(self));
        int count = values ? *reinterpret_cast<int *>(static_cast<char *>(values) + 24) : 0;
        if (*reinterpret_cast<int *>(static_cast<char *>(self) + 0x20) == 0 || !count)
            prefab = ensureDefault(self, "spawn");
    }
    original_instance(self, prefab, arg, flag, info);
}
static void poll(unsigned frame) {
    if (!enabled)
        return;
    if (frame % 60)
        return;
    const auto available = retain_active_leases ? available_memory() : 0;
    const bool retain = retain_active_leases && !changing_scene() && available > 112UL * 1024;
    unsigned held_leases = 0;
    for (auto at = states.begin(); at != states.end();) {
        auto self = SceneObjects::target(at->second.weak);
        bool alive = false;
        if (self) {
            void *args[] = {self};
            alive = *static_cast<bool *>(
                AssetLeases::unbox(call(method(object_type, "op_Implicit", 1), nullptr, args)));
        }
        if (alive) {
            if (release_templates && !retain) {
                auto &state = at->second;
                for (auto &entry : state.templates) {
                    auto spec = entry.first;
                    auto owner = spec->kind ? selector(self, spec->kind, spec->index) : self;
                    auto prefab = SceneObjects::target(entry.second);
                    const char *field_name = spec->kind ? "data" : "FishPrefabOrGroup";
                    if (prefab && read(owner, field_name) == prefab)
                        set(owner, field_name, nullptr);
                }
                for (auto &lease : state.leases) {
                    AssetLeases::release(lease.second);
                    ++template_releases;
                }
                if (!state.leases.empty())
                    template_collection_pending = true;
                state.leases.clear();
            }
            held_leases += at->second.leases.size();
            ++at;
            continue;
        }
        for (auto &lease : at->second.leases)
            AssetLeases::release(lease.second);
        for (auto &entry : at->second.templates)
            release_root(entry.second);
        for (auto &entry : at->second.bundles)
            release_bundle(entry.second);
        std::fprintf(stderr, "Fish prefab allocator released leases=%zu remaining=%zu\n",
                     at->second.leases.size(), states.size() - 1);
        release_root(at->second.prepared_selection);
        release_root(at->second.weak);
        at = states.erase(at);
    }
    if (retain && held_leases && frame % 300 == 0)
        std::fprintf(stderr, "Fish active leases retained frame=%u leases=%u available_kib=%lu\n", frame,
                     held_leases, available);
    if (!release_templates)
        return;
    if (template_collection) {
        auto operation = SceneObjects::target(template_collection);
        if (*static_cast<bool *>(
                AssetLeases::unbox(call(method(klass(operation), "get_isDone", 0), operation)))) {
            release_root(template_collection);
            template_collection = 0;
            std::fprintf(
                stderr,
                "Fish template collection complete frame=%u loads=%u reuses=%u released=%u allocators=%zu\n",
                frame, template_loads, template_reuses, template_releases, states.size());
        }
    }
    if (template_collection_pending && !template_collection && !prefetch.lease && !SceneWindow::pending &&
        !InstanceDependencies::collect_pending && !InstanceDependencies::collection) {
        if (!changing_scene())
            return;
        template_collection_pending = false;
        api<void (*)(int)>("il2cpp_gc_collect")(0);
        template_collection = SceneObjects::retain(
            call(method(type("UnityEngine.CoreModule", "UnityEngine", "Resources"), "UnloadUnusedAssets", 0),
                 nullptr));
        if (!template_collection)
            fail("fish template collection operation");
        std::fprintf(stderr, "Fish template collection starts frame=%u loads=%u reuses=%u released=%u\n",
                     frame, template_loads, template_reuses, template_releases);
    }
}
inline void *checked_hook(uintptr_t address, const uint32_t *code, void *replacement) {
    auto original = Arm64Hook::install(address, code, replacement);
    if (!original)
        fail("fish allocator ABI");
    return original;
}
inline void shutdown() {
    if (prefetch.lease)
        AssetLeases::release(prefetch.lease);
    prefetch = {};
    for (auto &entry : states) {
        auto &state = entry.second;
        for (auto &lease : state.leases)
            AssetLeases::release(lease.second);
        for (auto &object : state.templates)
            release_root(object.second);
        for (auto &bundle : state.bundles)
            release_bundle(bundle.second);
        release_root(state.prepared_selection);
        release_root(state.weak);
    }
    states.clear();
    release_root(template_collection);
    template_collection_pending = false;
}
inline void install(Managed::Lookup resolve, const char *root, const char *bindings = nullptr) {
    if (enabled)
        fail("fish allocator installation order");
    if (!resolve || !root)
        fail("fish asset root");
    Managed::lookup = resolve;
    const auto path = std::string(root) + "/fish-bindings.bin";
    if (!FishBindings::load(bindings ? bindings : path.c_str(), specs) || specs.size() != 2617)
        fail("fish asset bindings");
    for (const auto &spec : specs)
        paths[spec.path].push_back(&spec);
    const auto base = reinterpret_cast<uintptr_t>(resolve("il2cpp_init")) - 0x5bd45b4;
    const uint32_t ac[] = { 0xa9be57fe, 0xa9014ff4, 0xd00345f4, 0x9002fbf5 };
    const uint32_t fc[] = {0xd10183ff, 0xf9001bfe, 0xa90457f6, 0xa9054ff4};
    const uint32_t ic[] = {0xd103c3ff, 0xfd002bee, 0x6d0633ed, 0x6d072beb};
    const uint32_t rc[] = {0xd10283ff, 0xf90023fe, 0xa9056ffc, 0xa90667fa};
    original_awake = reinterpret_cast<decltype(original_awake)>(
        checked_hook(base + 0x7350a2c, ac, reinterpret_cast<void *>(awake)));
    original_first = reinterpret_cast<decltype(original_first)>(
        checked_hook(base + 0x735046c, fc, reinterpret_cast<void *>(first)));
    original_instance = reinterpret_cast<decltype(original_instance)>(
        checked_hook(base + 0x73513b8, ic, reinterpret_cast<void *>(instance)));
    original_random = reinterpret_cast<decltype(original_random)>(
        checked_hook(base + 0x7350c3c, rc, reinterpret_cast<void *>(random)));
    enabled = true;
    std::fprintf(stderr, "Fish asset bindings loaded: %zu\n", specs.size());
}
} // namespace FishResidency
