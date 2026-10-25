#pragma once
#include "pause_layout.h"
#include "phone_apps.h"
#include "../graphics/runtime.h"
#include <map>
#include <utility>
namespace PauseUI {
using namespace PhoneApps;
static bool enabled;
inline bool (*memory_checkpoint)();
static void (*original_start)(void *, void *), (*original_popup)(void *, void *),
    (*original_settings)(void *, void *), (*original_settings_start)(void *, void *);
struct State {
    uintptr_t weak;
    bool started = false;
    uintptr_t dependency_lease = 0;
    bool requested = false;
    void *popup_info = nullptr;
    bool settings_requested = false, settings_loaded = false;
    uintptr_t settings_weak = 0;
};
static std::map<void *, State> states;
static void retire(State &s) {
    AssetLeases::release(s.dependency_lease);
    if (auto setting = std::exchange(s.settings_weak, 0))
        PhoneApps::release(setting);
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
static void *content_bundle() {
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
    return bundle;
}
static void *clone_child(void *bundle, void *root, const Child &child) {
    auto bundle_type = type("UnityEngine.AssetBundleModule", "UnityEngine", "AssetBundle");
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
    return go;
}
static void settings_placeholder(void *self) {
    auto go = api<void *(*)(void *)>("il2cpp_object_new")(gameobject_type);
    AssetLeases::Root go_root(go);
    void *name_args[] = {PhoneApps::string("SettingPanel_Popup")};
    call(signature(gameobject_type, ".ctor", {"String"}), go, name_args);
    // Awake requires the serialized children, so the placeholder stays inactive.
    active(go, false);
    auto tr = call(method(gameobject_type, "get_transform", 0), go);
    bool world = false;
    void *parent_args[] = {transform(self), &world};
    call(signature(transform_type, "SetParent", {"Transform", "Boolean"}), tr, parent_args);
    auto setting_type = type("Assembly-CSharp", "", "SettingAppPanel");
    void *component_args[] = {boxedType(setting_type)};
    auto setting = call(signature(gameobject_type, "AddComponent", {"Type"}), go, component_args);
    if (!setting)
        fail("deferred settings component");
    set(self, "_settingAppPanel", setting);
}
static void load(void *self) {
    AssetLeases::Root self_root(self);
    auto root = transform(self);
    active(gameobject(self), false);
    auto bundle = content_bundle();
    AssetLeases::Root bundle_root(bundle);
    std::vector<void *> added;
    for (const auto &child : children) {
        if (!std::strcmp(child.name, "SettingPanel_Popup")) {
            settings_placeholder(self);
            added.push_back(nullptr);
            continue;
        }
        auto go = clone_child(bundle, root, child);
        added.push_back(go);
    }
    for (const auto &b : bindings)
        if (std::strcmp(b.target, "SettingPanel_Popup"))
            bind(root, b);
    for (size_t i = 0; i < added.size(); ++i)
        if (added[i])
            active(added[i], children[i].active);
    call(method(klass(self), "Init", 0), self);
    void *text_args[] = {gameobject(self)};
    call(method(type("Assembly-CSharp", "", "ObjectUtils"), "ResetTextAndFontInChildrens", 1),
         nullptr, text_args);
    original_start(self, nullptr);
    std::fprintf(stderr,
                 "Pause content restored: %zu children, settings deferred, original Start/Init complete\n",
                 added.size() - 1);
}
static void load_settings(void *self) {
    auto placeholder = gameobject(read(self, "_settingAppPanel"));
    AssetLeases::Root placeholder_root(placeholder);
    void *rename_args[] = {PhoneApps::string("DeferredSettings")};
    call(method(object_type, "set_name", 1), placeholder, rename_args);
    auto bundle = content_bundle();
    AssetLeases::Root bundle_root(bundle);
    auto go = clone_child(bundle, transform(self), children[12]);
    auto setting = PhoneApps::locate(transform(self), children[12].name, 3);
    set(self, "_settingAppPanel", setting);
    auto weak = api<uintptr_t (*)(void *, bool)>("il2cpp_gchandle_new_weakref")(setting, false);
    if (!weak || states.at(self).settings_weak)
        fail("pause settings identity");
    states.at(self).settings_weak = weak;
    void *text_args[] = {go};
    call(method(type("Assembly-CSharp", "", "ObjectUtils"), "ResetTextAndFontInChildrens", 1),
         nullptr, text_args);
    auto group = component(go, type("UnityEngine.UIModule", "UnityEngine", "CanvasGroup"));
    float hidden = 0;
    void *alpha_args[] = {&hidden};
    call(method(klass(group), "set_alpha", 1), group, alpha_args);
    dave_graphics_ui_created();
    active(go, true);
    void *destroy_args[] = {placeholder};
    call(signature(object_type, "Destroy", {"Object"}), nullptr, destroy_args);
    std::fprintf(stderr, "Pause settings content restored\n");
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
    auto found = states.find(self);
    if ((found != states.end() && found->second.requested) || !read(self, "ReturnLobbyPanel")) {
        auto &s = state(self);
        if (!s.started && !s.dependency_lease) {
            s.dependency_lease = AssetLeases::begin("PortMaster/PauseDependencies");
            std::fprintf(stderr, "Pause dependencies requested\n");
        }
        s.requested = true;
        s.popup_info = info;
        return;
    }
    original_popup(self, info);
}
static bool settings_ready(void *self) {
    auto setting = read(self, "_settingAppPanel");
    bool initialized = false;
    api<void (*)(void *, void *, void *)>("il2cpp_field_get_value")(
        setting, field(setting, "_initialized"), &initialized);
    return initialized;
}
static void settings(void *self, void *info) {
    auto found = states.find(self);
    if (found == states.end() ||
        (found->second.settings_loaded && !found->second.requested && settings_ready(self))) {
        original_settings(self, info);
        return;
    }
    auto &s = found->second;
    s.settings_requested = s.requested = true;
    s.popup_info = info;
}
static void settings_start(void *self, void *info) {
    for (const auto &entry : states)
        if (entry.second.settings_weak && PhoneApps::target(entry.second.settings_weak) == self &&
            PhoneApps::alive(PhoneApps::target(entry.second.weak))) {
            std::fprintf(stderr, "Pause settings keyboard preload omitted\n");
            return;
        }
    original_settings_start(self, info);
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
    const uint32_t settings_code[] = {0xf81e0ffe, 0xa9014ff4, 0x90036834, 0xaa0003f3};
    original_settings = reinterpret_cast<decltype(original_settings)>(
        Arm64Hook::install(base + 0x6f07e38, settings_code, reinterpret_cast<void *>(settings)));
    const uint32_t settings_start_code[] = {0xd10183ff, 0xa90457fe, 0xa9054ff4, 0xd00360d4};
    original_settings_start = reinterpret_cast<decltype(original_settings_start)>(
        Arm64Hook::install(base + 0x6ff22c8, settings_start_code, reinterpret_cast<void *>(settings_start)));
    if (!original_start || !original_popup || !original_settings || !original_settings_start)
        fail("pause native hook");
    enabled = true;
}
static void poll(unsigned frame) {
    if (!enabled || states.empty())
        return;
    std::vector<std::pair<void *, uintptr_t>> pending;
    for (const auto &entry : states)
        if (entry.second.requested || frame % 60 == 0)
            pending.emplace_back(entry.first, entry.second.weak);
    for (const auto &entry : pending) {
        auto key = entry.first;
        auto weak = entry.second;
        auto current = [&]() -> State * {
            auto found = states.find(key);
            return found != states.end() && found->second.weak == weak ? &found->second : nullptr;
        };
        auto s = current();
        if (!s)
            continue;
        auto owner = PhoneApps::target(weak);
        if (!PhoneApps::alive(owner)) {
            auto dead = *s;
            states.erase(key);
            retire(dead);
            continue;
        }
        if (!s->requested)
            continue;
        AssetLeases::Root owner_root(owner);
        if (s->settings_requested &&
            !*static_cast<bool *>(AssetLeases::unbox(call(method(gameobject_type, "get_activeInHierarchy", 0),
                                                        gameobject(owner))))) {
            s->requested = s->settings_requested = false;
            s->popup_info = nullptr;
            if (s->settings_loaded)
                active(gameobject(read(owner, "_settingAppPanel")), false);
            continue;
        }
        if (!s->started || (s->settings_requested && !s->settings_loaded)) {
            if (!AssetLeases::ready(s->dependency_lease) || (memory_checkpoint && !memory_checkpoint()))
                continue;
            const bool setting = s->settings_requested;
            if (setting)
                load_settings(owner);
            else
                load(owner);
            s = current();
            if (!s)
                continue;
            if (setting)
                s->settings_loaded = true;
            else
                s->started = true;
            continue;
        }
        if (s->settings_requested) {
            if (!settings_ready(owner)) {
                auto go = gameobject(read(owner, "_settingAppPanel"));
                if (!*static_cast<bool *>(AssetLeases::unbox(call(method(gameobject_type, "get_activeSelf", 0), go))))
                    active(go, true);
                continue;
            }
        }
        if (memory_checkpoint && !memory_checkpoint())
            continue;
        s = current();
        if (!s)
            continue;
        s->requested = false;
        auto info = std::exchange(s->popup_info, nullptr);
        const bool setting = std::exchange(s->settings_requested, false);
        if (setting)
            original_settings(owner, info);
        else
            original_popup(owner, info);
    }
}
static void shutdown() {
    for (auto &entry : states)
        retire(entry.second);
    states.clear();
}
} // namespace PauseUI
