#pragma once
#include "arm64_hook.h"
#include "asset_lease.h"
#include "effect_bindings.h"
#include <iterator>
#include <map>

namespace SceneEffects {
using namespace SceneObjects;
using Spec = EffectBindings::Spec;
inline std::vector<Spec> specs;
inline constexpr const char *markers[] = {
    "Breath", "DiveBubble", "ShortBreath", "VFX_Immune_Property_Body_A_01"};
inline bool enabled;
inline void *(*original_find)(void *, void *, void *);
inline void *(*original_origin)(void *, void *, void *);
inline bool (*original_count)(void *, void *, int, void *);
struct State {
    uintptr_t weak;
    std::map<const Spec *, uintptr_t> leases;
};
inline std::map<void *, State> states;

inline bool equals(void *text, const char *name) {
    if (!text)
        return false;
    const auto count = api<int (*)(void *)>("il2cpp_string_length")(text);
    if (count < 0 || size_t(count) != std::strlen(name))
        return false;
    const auto chars = api<const uint16_t *(*)(void *)>("il2cpp_string_chars")(text);
    for (int i = 0; i < count; ++i)
        if (chars[i] != uint8_t(name[i]))
            return false;
    return true;
}

inline void *dictionary(void *self) {
    void *cursor = nullptr;
    while (auto f = api<void *(*)(void *, void **)>("il2cpp_class_get_fields")(klass(self), &cursor)) {
        if (api<size_t (*)(void *)>("il2cpp_field_get_offset")(f) != 0x38)
            continue;
        void *value = nullptr;
        api<void (*)(void *, void *, void *)>("il2cpp_field_get_value")(self, f, &value);
        if (!value)
            fail("effects dictionary missing");
        return value;
    }
    fail("effects dictionary layout");
}

inline void retire(State &state) {
    for (auto &entry : state.leases)
        AssetLeases::release(entry.second);
    SceneObjects::release(state.weak);
    state.leases.clear();
    state.weak = 0;
}

inline void *ensure(void *self, void *key) {
    if (auto existing = original_find(self, key, nullptr))
        return existing;
    const Spec *spec = nullptr;
    for (const auto &candidate : specs)
        if (equals(key, candidate.name.c_str())) {
            spec = &candidate;
            break;
        }
    if (!spec)
        return nullptr;
    for (auto marker : markers)
        if (!original_find(self, api<void *(*)(const char *)>("il2cpp_string_new")(marker), nullptr))
            return nullptr;
    initialize();
    AssetLeases::Root manager_root(self), key_root(key);
    auto at = states.find(self);
    if (at != states.end() && SceneObjects::target(at->second.weak) != self) {
        retire(at->second);
        states.erase(at);
        at = states.end();
    }
    if (at == states.end())
        at = states.emplace(self, State{api<uintptr_t (*)(void *, bool)>("il2cpp_gchandle_new_weakref")(self, false), {}}).first;
    auto &state = at->second;
    if (state.leases.count(spec))
        fail("effects lease without pool entry");
    auto lease = AssetLeases::begin(spec->key.c_str());
    auto prefab = AssetLeases::wait(lease);
    state.leases.emplace(spec, lease);
    if (!equals(call(method(object_type, "get_name", 0), prefab), spec->name.c_str()))
        fail("effects prefab identity");
    auto info = api<void *(*)(void *)>("il2cpp_object_new")(type("Assembly-CSharp", "", "EffectPoolInfo"));
    AssetLeases::Root info_root(info);
    call(method(klass(info), ".ctor", 0), info);
    if (api<size_t (*)(void *)>("il2cpp_field_get_offset")(field(info, "effect")) != 0x10 ||
        api<size_t (*)(void *)>("il2cpp_field_get_offset")(field(info, "poolCount")) != 0x18 ||
        api<size_t (*)(void *)>("il2cpp_field_get_offset")(field(info, "defaultMakeEffect")) != 0x1c)
        fail("effect info layout");
    set(info, "effect", prefab);
    int count = spec->count;
    bool prewarm = false;
    api<void (*)(void *, void *, void *)>("il2cpp_field_set_value")(info, field(info, "poolCount"), &count);
    api<void (*)(void *, void *, void *)>("il2cpp_field_set_value")(info, field(info, "defaultMakeEffect"), &prewarm);
    auto dict = dictionary(self);
    void *args[] = {key, info};
    call(method(klass(dict), "Add", 2), dict, args);
    void *create_args[] = {key};
    call(method(klass(self), "CreateEffectInPool", 1), self, create_args);
    std::fprintf(stderr, "Scene effect loaded name=%s pool=%d retained=%zu\n",
                 spec->name.c_str(), spec->count, state.leases.size());
    return info;
}

inline void *find(void *self, void *key, void *) { return ensure(self, key); }
inline void *origin(void *self, void *key, void *info) {
    ensure(self, key);
    return original_origin(self, key, info);
}
inline bool count(void *self, void *key, int limit, void *info) {
    const auto allowed = original_count(self, key, limit, info);
    if (allowed)
        ensure(self, key);
    return allowed;
}

inline void poll(unsigned frame) {
    if (!enabled || frame % 60 || states.empty())
        return;
    for (auto at = states.begin(); at != states.end();) {
        auto manager = SceneObjects::target(at->second.weak);
        bool live = false;
        if (manager) {
            void *args[] = {manager};
            live = *static_cast<bool *>(unbox(call(method(object_type, "op_Implicit", 1), nullptr, args)));
        }
        if (live) {
            ++at;
            continue;
        }
        const auto count = at->second.leases.size();
        retire(at->second);
        at = states.erase(at);
        std::fprintf(stderr, "Scene effects released leases=%zu\n", count);
    }
}

inline void shutdown() {
    for (auto &entry : states)
        retire(entry.second);
    states.clear();
}

inline void install(Managed::Lookup resolve, const char *root, const char *bindings = nullptr) {
    if (enabled || !root || !states.empty())
        fail("effects installation order");
    lookup = resolve;
    const auto path = std::string(root) + "/effects-bindings.bin";
    if (!EffectBindings::load(bindings ? bindings : path.c_str(), specs) || specs.size() != 50)
        fail("effect asset bindings");
    const auto base = reinterpret_cast<uintptr_t>(api<void *>("il2cpp_init")) - 0x5bd45b4;
    const uint32_t find_code[] = { 0xa9be57fe, 0xa9014ff4, 0x90036fd5, 0xaa0103f3 };
    const uint32_t origin_code[] = { 0xa9be57fe, 0xa9014ff4, 0xf0036fb5, 0xaa0103f3 };
    const uint32_t count_code[] = { 0xf81d0ffe, 0xa90157f6, 0xa9024ff4, 0x90036fd6 };
    original_find = reinterpret_cast<decltype(original_find)>(
        Arm64Hook::install(base + 0x6e13e74, find_code, reinterpret_cast<void *>(find)));
    original_origin = reinterpret_cast<decltype(original_origin)>(
        Arm64Hook::install(base + 0x6e14a98, origin_code, reinterpret_cast<void *>(origin)));
    original_count = reinterpret_cast<decltype(original_count)>(
        Arm64Hook::install(base + 0x6e13d2c, count_code, reinterpret_cast<void *>(count)));
    if (!original_find || !original_origin || !original_count)
        fail("effect native hook");
    enabled = true;
    std::fprintf(stderr, "Scene effects deferred count=%zu original_prewarmed=%zu\n", specs.size(), std::size(markers));
}
} // namespace SceneEffects
