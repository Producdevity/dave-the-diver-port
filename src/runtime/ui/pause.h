#pragma once
#include "pause_layout.h"
#include "phone_apps.h"
#include <map>
namespace PauseUI {
using namespace PhoneApps;
static bool enabled;
inline bool (*memory_checkpoint)();
static void (*original_start)(void *, void *), (*original_popup)(void *, void *);
struct State {
    uintptr_t weak;
    bool started = false;
    uintptr_t dependency_lease = 0;
    bool requested = false;
    void *popup_info = nullptr;
};
static std::map<void *, State> states;
static void retire(State &s) {
    AssetLeases::release(s.dependency_lease);
    PhoneApps::release(s.weak);
    s.weak = 0;
}
static State &state(void *self) {
    for (auto it = states.begin(); it != states.end();) {
        if (!PhoneApps::target(it->second.weak)) {
            retire(it->second);
            it = states.erase(it);
        } else
            ++it;
    }
    auto found = states.find(self);
    if (found != states.end()) {
        if (PhoneApps::target(found->second.weak) == self)
            return found->second;
        retire(found->second);
        states.erase(found);
    }
    return states
        .emplace(self, State{api<uintptr_t (*)(void *, bool)>("il2cpp_gchandle_new_weakref")(
                           self, false)})
        .first->second;
}
static void *array(void *value) {
    if (api<unsigned (*)(void *)>("il2cpp_class_get_rank")(klass(value)))
        return value;
    return read(value, "_items");
}
static void bind(void *root, const PhoneApps::BindingSpec &b) {
    auto source = PhoneApps::locate(root, b.source, b.source_component);
    auto value = PhoneApps::locate(root, b.target, b.target_component);
    auto event_type = type("UnityEngine.CoreModule", "UnityEngine.Events", "UnityEventBase");
    auto assignable = api<bool (*)(void *, void *)>("il2cpp_class_is_assignable_from");
    std::vector<void *> events;
    for (size_t i = 0; i < b.fields.size(); ++i) {
        if (assignable(event_type, klass(source)))
            events.push_back(source);
        const char *f = b.fields[i];
        const bool last = i + 1 == b.fields.size();
        if (f[0] == '[') {
            auto a = array(source);
            auto index = std::strtoul(f + 1, nullptr, 10);
            if (!a || index >= length(a))
                fail("pause binding index");
            if (last)
                arraySet(a, index, value);
            else
                source = entries(a)[index];
        } else if (last)
            set(source, f, value);
        else
            source = read(source, f);
        if (!last && !source)
            fail("pause binding field");
    }
    for (auto event : events)
        call(method(event_type, "DirtyPersistentCalls", 0), event);
}
static void load(void *self, State &s) {
    AssetLeases::Root self_root(self);
    if (!s.dependency_lease || !AssetLeases::ready(s.dependency_lease))
        fail("pause dependencies not ready");
    auto root = transform(self);
    active(gameobject(self), false);
    auto bundle_type = type("UnityEngine.AssetBundleModule", "UnityEngine", "AssetBundle");
    auto all = call(method(bundle_type, "GetAllLoadedAssetBundles_Native", 0), nullptr);
    AssetLeases::Root bundle_roots(all);
    void *bundle = nullptr;
    void *check[] = {PhoneApps::string(children[0].asset)};
    for (size_t i = 0; i < length(all); ++i) {
        auto candidate = entries(all)[i];
        auto result = call(method(bundle_type, "Contains", 1), candidate, check);
        if (*static_cast<bool *>(api<void *(*)(void *)>("il2cpp_object_unbox")(result))) {
            if (bundle)
                fail("duplicate pause bundle");
            bundle = candidate;
        }
    }
    if (!bundle)
        fail("pause content bundle missing");
    std::vector<void *> added;
    for (const auto &child : children) {
        void *args[] = {PhoneApps::string(child.asset), boxedType(gameobject_type)};
        auto prefab = call(signature(bundle_type, "LoadAsset", {"String", "Type"}), bundle, args);
        if (!prefab)
            fail("pause child asset");
        bool world = false;
        void *clone_args[] = {prefab, root, &world};
        auto go = call(instantiate, nullptr, clone_args);
        if (!go)
            fail("pause child instance");
        void *name_args[] = {PhoneApps::string(child.name)};
        call(method(object_type, "set_name", 1), go, name_args);
        added.push_back(go);
    }
    for (const auto &b : bindings)
        bind(root, b);
    for (size_t i = 0; i < added.size(); ++i)
        active(added[i], children[i].active);
    call(method(klass(self), "Init", 0), self);
    void *text_args[] = {gameobject(self)};
    call(method(type("Assembly-CSharp", "", "ObjectUtils"), "ResetTextAndFontInChildrens", 1),
         nullptr, text_args);
    original_start(self, nullptr);
    s.started = true;
    if (memory_checkpoint)
        memory_checkpoint();
    std::fprintf(stderr,
                 "Pause content restored: %zu children, %zu bindings, original "
                 "Start/Init complete\n",
                 added.size(), std::size(bindings));
}
static void start(void *self, void *info) {
    initialize();
    if (read(self, "ReturnLobbyPanel")) {
        auto found = states.find(self);
        if (found == states.end() || !found->second.started)
            original_start(self, info);
        return;
    }
    state(self);
    active(gameobject(self), false);
    std::fprintf(stderr, "Pause content deferred until menu opens\n");
}
static void popup(void *self, void *info) {
    initialize();
    if (!read(self, "ReturnLobbyPanel")) {
        auto &s = state(self);
        if (!s.dependency_lease) {
            s.dependency_lease = AssetLeases::begin("PortMaster/PauseDependencies");
            std::fprintf(stderr, "Pause dependencies requested\n");
        }
        s.requested = true;
        s.popup_info = info;
        return;
    }
    original_popup(self, info);
}
static void install(Managed::Lookup resolve) {
    if (enabled || !states.empty())
        fail("pause installation order");
    lookup = resolve;
    const auto base = reinterpret_cast<uintptr_t>(lookup("il2cpp_init")) - 0x5bd45b4;
    const uint32_t start_code[] = {0xd10103ff, 0xf9000bfe, 0xa90257f6, 0xa9034ff4};
    const uint32_t popup_code[] = { 0xf81d0ffe, 0xa90157f6, 0xa9024ff4, 0x90036834 };
    original_start = reinterpret_cast<decltype(original_start)>(
        Arm64Hook::install(base + 0x6f076d8, start_code, reinterpret_cast<void *>(start)));
    original_popup = reinterpret_cast<decltype(original_popup)>(
        Arm64Hook::install(base + 0x6f078f8, popup_code, reinterpret_cast<void *>(popup)));
    if (!original_start || !original_popup)
        fail("pause native hook");
    enabled = true;
}
static void poll(unsigned frame) {
    if (!enabled || states.empty())
        return;
    for (auto it = states.begin(); it != states.end();) {
        if (!it->second.requested && frame % 60) {
            ++it;
            continue;
        }
        auto owner = PhoneApps::target(it->second.weak);
        if (PhoneApps::alive(owner)) {
            auto &s = it->second;
            if (s.requested && AssetLeases::ready(s.dependency_lease)) {
                if (memory_checkpoint && !memory_checkpoint()) {
                    ++it;
                    continue;
                }
                s.requested = false;
                load(owner, s);
                original_popup(owner, s.popup_info);
                s.popup_info = nullptr;
            }
            ++it;
            continue;
        }
        retire(it->second);
        it = states.erase(it);
    }
}
static void shutdown() {
    for (auto &entry : states)
        retire(entry.second);
    states.clear();
}
} // namespace PauseUI
