#include "../src/runtime/ui/pause.h"
#include <cassert>

extern "C" void dave_graphics_ui_created(void) {}

struct Object { bool alive = true, active = true; };
static Object owner, resource_type;
static bool checkpoint_ready, settings_initialized;
static unsigned checkpoints, popups, settings_calls, settings_starts;
static void *popup_info;
static std::map<uintptr_t, void *> roots;
static uintptr_t next_handle;
static void *identity(void *p) { return p; }
static void *domain() { return &resource_type; }
static void *assembly(void *, const char *) { return domain(); }
static void *find_type(void *, const char *, const char *) { return domain(); }
static void *method(void *, const char *name, int) { return const_cast<char *>(name); }
static void *field(void *, const char *name) { return const_cast<char *>(name); }
static void read_field(void *, void *entry, void *value) {
    if (!std::strcmp(static_cast<const char *>(entry), "_initialized")) {
        *static_cast<bool *>(value) = settings_initialized;
        return;
    }
    if (!std::strcmp(static_cast<const char *>(entry), "_settingAppPanel")) {
        *static_cast<void **>(value) = &resource_type;
        return;
    }
    assert(!std::strcmp(static_cast<const char *>(entry), "ReturnLobbyPanel"));
    *static_cast<void **>(value) = &owner;
}
static uintptr_t retain(void *p, bool pinned) {
    assert(p && !pinned);
    roots[++next_handle] = p;
    return next_handle;
}
static void free_handle(uintptr_t handle) { assert(roots.erase(handle) == 1); }
static void *target(uintptr_t handle) { return roots.at(handle); }
static void *invoke(void *entry, void *self, void **args, void **exception) {
    *exception = nullptr;
    auto name = static_cast<const char *>(entry);
    if (!std::strcmp(name, "op_Implicit"))
        return &static_cast<Object *>(args[0])->alive;
    if (!std::strcmp(name, "get_gameObject"))
        return self;
    if (!std::strcmp(name, "get_activeInHierarchy") || !std::strcmp(name, "get_activeSelf"))
        return &static_cast<Object *>(self)->active;
    if (!std::strcmp(name, "SetActive")) {
        static_cast<Object *>(self)->active = *static_cast<bool *>(args[0]);
        return nullptr;
    }
    assert(false);
    return nullptr;
}
static void *lookup(const char *name) {
#define API(symbol, fn) if (!std::strcmp(name, symbol)) return reinterpret_cast<void *>(fn)
    API("il2cpp_object_get_class", identity);
    API("il2cpp_class_get_method_from_name", method);
    API("il2cpp_runtime_invoke", invoke);
    API("il2cpp_gchandle_new", retain);
    API("il2cpp_gchandle_free", free_handle);
    API("il2cpp_gchandle_get_target", target);
    API("il2cpp_object_unbox", identity);
    API("il2cpp_domain_get", domain);
    API("il2cpp_domain_assembly_open", assembly);
    API("il2cpp_assembly_get_image", identity);
    API("il2cpp_class_from_name", find_type);
    API("il2cpp_class_get_field_from_name", field);
    API("il2cpp_field_get_value", read_field);
#undef API
    std::fprintf(stderr, "Unexpected API: %s\n", name);
    assert(false);
    return nullptr;
}
static bool checkpoint() { ++checkpoints; return checkpoint_ready; }
static void popup(void *self, void *info) {
    assert(self == &owner && !PauseUI::states.at(self).requested);
    ++popups;
    popup_info = info;
}
static void settings(void *self, void *info) {
    assert(self == &owner && PauseUI::states.at(self).settings_loaded && !PauseUI::states.at(self).requested);
    ++settings_calls;
    popup_info = info;
}
static void settings_start(void *, void *) { ++settings_starts; }
static void prepare() {
    owner.alive = true;
    PauseUI::State state{retain(&owner, false)};
    state.started = state.requested = true;
    PauseUI::states.emplace(&owner, state);
}
int main() {
    Managed::lookup = lookup;
    PhoneApps::object_type = PhoneApps::gameobject_type = PhoneApps::component_type = domain();
    PauseUI::enabled = true;
    PauseUI::memory_checkpoint = checkpoint;
    PauseUI::original_popup = popup;
    PauseUI::original_settings = settings;
    PauseUI::original_settings_start = settings_start;
    prepare();
    PauseUI::poll(1);
    assert(checkpoints == 1 && !popups && roots.size() == 1);
    PauseUI::popup(&owner, &resource_type);
    PauseUI::poll(2);
    assert(checkpoints == 2 && !popups);
    checkpoint_ready = true;
    PauseUI::poll(3);
    assert(popups == 1 && popup_info == &resource_type);
    PauseUI::popup(&owner, &owner);
    assert(popups == 2 && popup_info == &owner);
    PauseUI::settings(&owner, &owner);
    assert(PauseUI::states.at(&owner).settings_requested && !settings_calls);
    PauseUI::states.at(&owner).settings_loaded = true;
    checkpoint_ready = false;
    PauseUI::poll(4);
    PauseUI::settings(&owner, &resource_type);
    assert(!settings_calls);
    checkpoint_ready = true;
    PauseUI::poll(5);
    assert(!settings_calls);
    settings_initialized = true;
    PauseUI::poll(6);
    assert(settings_calls == 1 && popup_info == &resource_type && popups == 2);
    PauseUI::settings(&owner, &owner);
    assert(settings_calls == 2 && popup_info == &owner);
    PauseUI::poll(60);
    assert(settings_calls == 2 && popups == 2);
    settings_initialized = false;
    PauseUI::settings(&owner, &owner);
    owner.active = false;
    PauseUI::poll(61);
    assert(!PauseUI::states.at(&owner).requested && !resource_type.active && settings_calls == 2);
    owner.active = true;
    PauseUI::settings(&owner, &owner);
    PauseUI::poll(62);
    assert(resource_type.active && settings_calls == 2);
    settings_initialized = true;
    PauseUI::poll(63);
    assert(settings_calls == 3);
    PauseUI::states.at(&owner).settings_weak = retain(&resource_type, false);
    PauseUI::settings_start(&resource_type, nullptr);
    assert(!settings_starts);
    Object unrelated;
    PauseUI::settings_start(&unrelated, nullptr);
    assert(settings_starts == 1);
    owner.alive = false;
    PauseUI::settings_start(&resource_type, nullptr);
    assert(settings_starts == 2);
    owner.alive = true;
    PauseUI::shutdown();
    assert(roots.empty());
    prepare();
    owner.alive = false;
    PauseUI::poll(61);
    assert(roots.empty() && PauseUI::states.empty() && settings_calls == 3 && popups == 2);
    std::puts("PASS pause/settings initialization, repeated requests, cancellation, checkpoint deferral and cleanup");
}
