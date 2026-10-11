#pragma once
#include "../managed/arm64_hook.h"
#include "../managed/asset_lease.h"
#include "phone_panels.h"
#include <cstdlib>
#include <iterator>
#include <string>
#include <vector>
namespace PhoneApps {
using namespace Managed;
static void *object_type;
static void *gameobject_type;
static void *component_type;
static void *transform_type;
static void *instantiate;
static uintptr_t native_base;
static std::string bundle_path;
static void initialize() {
    if (object_type)
        return;
    object_type = type("UnityEngine.CoreModule", "UnityEngine", "Object");
    gameobject_type = type("UnityEngine.CoreModule", "UnityEngine", "GameObject");
    component_type = type("UnityEngine.CoreModule", "UnityEngine", "Component");
    transform_type = type("UnityEngine.CoreModule", "UnityEngine", "Transform");
    instantiate = signature(object_type, "Instantiate", {"Object", "Transform", "Boolean"});
}
static void *gameobject(void *self) { return call(method(component_type, "get_gameObject", 0), self); }
static void *transform(void *self) { return call(method(component_type, "get_transform", 0), self); }
static void active(void *self, bool value) {
    void *args[] = {&value};
    call(method(gameobject_type, "SetActive", 1), self, args);
}
static void *component(void *self, void *owner) {
    void *args[] = {boxedType(owner)};
    return call(signature(gameobject_type, "GetComponent", {"Type"}), self, args);
}
static void (*original_show)(void *, void *);
static void (*original_execute)(void *, int, void *);
static uintptr_t bundle_handle, phone_handle, dependency_lease;
static std::vector<uintptr_t> instance_handles;
static bool enabled, loading;
static unsigned opened_frame, current_frame;
static void *string(const char *text) { return api<void *(*)(const char *)>("il2cpp_string_new")(text); }
static void *target(uintptr_t handle) {
    return api<void *(*)(uintptr_t)>("il2cpp_gchandle_get_target")(handle);
}
static uintptr_t retain(void *object) {
    return api<uintptr_t (*)(void *, bool)>("il2cpp_gchandle_new")(object, false);
}
static void release(uintptr_t handle) { api<void (*)(uintptr_t)>("il2cpp_gchandle_free")(handle); }
static bool alive(void *value) {
    if (!value)
        return false;
    void *args[] = {value};
    return *static_cast<bool *>(
        SceneObjects::unbox(call(method(object_type, "op_Implicit", 1), nullptr, args)));
}
static void unload(void *self);
static void *locate(void *root, const char *path, int index) {
    initialize();
    void *args[] = {string(path)};
    auto tr = *path ? call(method(transform_type, "Find", 1), root, args) : root;
    if (!tr) {
        std::fprintf(stderr, "Missing phone node %s\n", path);
        fail("panel binding node");
    }
    auto go = gameobject(tr);
    if (index < 0)
        return go;
    void *component_args[] = {boxedType(component_type)};
    auto array = call(signature(gameobject_type, "GetComponents", {"Type"}), go, component_args);
    if (!array || length(array) <= size_t(index))
        fail("panel binding component");
    return entries(array)[index];
}
static void assign(void *root, const BindingSpec &b, bool clear = false) {
    auto source = locate(root, b.source, b.source_component);
    auto value = clear ? nullptr : locate(root, b.target, b.target_component);
    void *event = nullptr;
    for (size_t i = 0; i + 1 < b.fields.size(); ++i) {
        auto name = b.fields[i];
        if (name[0] == '[') {
            auto array = read(source, "_items");
            auto index = std::strtoul(name + 1, nullptr, 10);
            if (!array || index >= length(array))
                fail("panel event index");
            source = entries(array)[index];
        } else
            source = read(source, name);
        if (!source)
            fail("panel binding field");
        if (i == 0 && b.fields.size() > 1)
            event = source;
    }
    set(source, b.fields.back(), value);
    if (event)
        call(method(type("UnityEngine.CoreModule", "UnityEngine.Events", "UnityEventBase"),
                    "DirtyPersistentCalls", 0),
             event);
}
static int panelIndex(const char *path) {
    for (size_t i = 0; i < std::size(panels); ++i) {
        std::string needle = "/ContentsRoot/";
        needle += panels[i].name;
        needle += "/";
        std::string text = path;
        text += "/";
        if (text.find(needle) != std::string::npos)
            return int(i);
    }
    return -1;
}
static void load(void *self, int requested = -1) {
    if (loading)
        return;
    initialize();
    if (bundle_handle && target(phone_handle) != self) {
        auto previous = target(phone_handle);
        unload(alive(previous) ? previous : nullptr);
    }
    bool needed = false;
    for (size_t i = 0; i < std::size(panels); ++i)
        if ((requested < 0 || panels[i].id == requested) &&
            (instance_handles.empty() || !instance_handles[i]))
            needed = true;
    if (!needed)
        return;
    loading = true;
    initialize();
    auto bundle_type = type("UnityEngine.AssetBundleModule", "UnityEngine", "AssetBundle");
    auto root = call(method(transform_type, "get_root", 0), transform(self));
    void *parent_args[] = {string("DavePhone/Root/Bone_Phone/Canvas/UIRoot/ContentsRoot")};
    auto parent = call(method(transform_type, "Find", 1), root, parent_args);
    if (!parent)
        fail("phone contents parent");
    const char *path = bundle_path.c_str();
    void *bundle = nullptr;
    if (!bundle_handle) {
        dependency_lease = AssetLeases::begin("PortMaster/PhoneDependencies");
        AssetLeases::wait(dependency_lease);
        void *file_args[] = {string(path)};
        auto request = call(signature(bundle_type, "LoadFromFileAsync", {"String"}), nullptr, file_args);
        if (!request)
            fail("phone bundle request");
        auto request_handle = retain(request);
        bundle = call(method(type("UnityEngine.AssetBundleModule", "UnityEngine", "AssetBundleCreateRequest"),
                             "get_assetBundle", 0),
                      request);
        release(request_handle);
        if (!bundle)
            fail("phone bundle load");
        bundle_handle = retain(bundle);
        phone_handle = api<uintptr_t (*)(void *, bool)>("il2cpp_gchandle_new_weakref")(self, false);
        instance_handles.resize(std::size(panels), 0);
    } else
        bundle = target(bundle_handle);
    std::vector<size_t> added;
    for (size_t i = 0; i < std::size(panels); ++i) {
        const auto &panel = panels[i];
        if (instance_handles[i] || (requested >= 0 && panel.id != requested))
            continue;

        void *args[] = {string(panel.asset), boxedType(gameobject_type)};
        auto prefab = call(signature(bundle_type, "LoadAsset", {"String", "Type"}), bundle, args);
        if (!prefab)
            fail(panel.name);
        bool world = false;
        void *clone_args[] = {prefab, parent, &world};
        auto go = call(instantiate, nullptr, clone_args);
        if (!go)
            fail("phone panel clone");
        void *name_args[] = {string(panel.name)};
        call(method(object_type, "set_name", 1), go, name_args);
        instance_handles[i] = retain(go);
        added.push_back(i);
    }
    for (const auto &b : bindings) {
        int source = panelIndex(b.source), dest = panelIndex(b.target);
        if ((source < 0 || instance_handles[source]) && (dest < 0 || instance_handles[dest]))
            assign(root, b);
    }
    for (auto i : added)
        active(target(instance_handles[i]), panels[i].active);
    active(gameobject(self), true);
    auto app_type = type("Assembly-CSharp", "", "PhoneAppBase");
    auto controller = klass(self);
    for (auto i : added) {
        auto go = target(instance_handles[i]);
        auto app = component(go, app_type);
        if (!app)
            fail("phone app component");

        auto init = method(klass(app), "Init", 0);
        call(init, app);
        void *args[] = {go};
        call(method(controller, "OnPhoneAppLoaded", 1), self, args);
    }
    loading = false;
    opened_frame = current_frame;
    std::fprintf(stderr, "Phone panels loaded: %zu; original Init and registration completed\n",
                 added.size());
}
static void show(void *self, void *info) {
    load(self, 14060022);
    original_show(self, info);
}
static void execute(void *self, int app, void *info) {
    load(self, app);
    original_execute(self, app, info);
}
static void unload(void *self) {
    if (self) {
        auto root = call(method(transform_type, "get_root", 0), transform(self));
        for (const auto &b : bindings) {
            bool owned = false;
            for (const auto &panel : panels) {
                std::string path = "/ContentsRoot/";
                path += panel.name;
                path += "/";
                std::string source = b.source;
                source += "/";
                if (source.find(path) != std::string::npos)
                    owned = true;
            }
            if (!owned)
                assign(root, b, true);
        }
        auto dictionary = read(self, "m_ContentsDic");
        for (const auto &panel : panels) {
            int id = panel.id;
            void *args[] = {&id};
            call(method(klass(dictionary), "Remove", 1), dictionary, args);
        }
    }
    for (auto handle : instance_handles) {
        if (!handle)
            continue;
        auto instance = target(handle);
        if (alive(instance)) {
            bool allow_assets = false;
            void *args[] = {instance, &allow_assets};
            call(signature(object_type, "DestroyImmediate", {"Object", "Boolean"}), nullptr, args);
        }
        release(handle);
    }
    instance_handles.clear();
    auto bundle = target(bundle_handle);
    bool all = true;
    void *args[] = {&all};
    call(method(klass(bundle), "Unload", 1), bundle, args);
    release(bundle_handle);
    bundle_handle = 0;
    release(phone_handle);
    phone_handle = 0;
    AssetLeases::release(dependency_lease);
    api<void (*)(int)>("il2cpp_gc_collect")(0);
    std::fprintf(stderr, "Phone panels released after the original phone closed\n");
}
static void poll(unsigned frame) {
    current_frame = frame;
    if (!enabled || !bundle_handle || loading || frame < opened_frame + 120 || frame % 30)
        return;
    auto self = target(phone_handle);
    if (!alive(self)) {
        unload(nullptr);
        return;
    }
    auto opened = call(method(klass(self), "get_IsOpened", 0), self);
    auto active_result = call(method(gameobject_type, "get_activeInHierarchy", 0), gameobject(self));
    if (!*static_cast<bool *>(api<void *(*)(void *)>("il2cpp_object_unbox")(opened)) &&
        !*static_cast<bool *>(api<void *(*)(void *)>("il2cpp_object_unbox")(active_result)))
        unload(self);
}
static void install(Managed::Lookup resolve, const char *asset_root) {
    Managed::lookup = resolve;
    native_base = reinterpret_cast<uintptr_t>(resolve("il2cpp_init")) - 0x5bd45b4;
    bundle_path = std::string(asset_root) + "/phone-apps.bundle";
    const uint32_t show_code[] = {0xd10183ff, 0xa90457fe, 0xa9054ff4, 0xb0031d35};
    const uint32_t execute_code[] = {0xa9be57fe, 0xa9014ff4, 0x90031d35, 0x2a0103f4};
    original_show = reinterpret_cast<decltype(original_show)>(
        Arm64Hook::install(native_base + 0x71d1d80, show_code, reinterpret_cast<void *>(show)));
    original_execute = reinterpret_cast<decltype(original_execute)>(
        Arm64Hook::install(native_base + 0x71d2ed4, execute_code, reinterpret_cast<void *>(execute)));
    {
        const uintptr_t offsets[] = {0x71dbb98, 0x809c36c, 0x809cb18};
        const long page_size = sysconf(_SC_PAGESIZE);
        if (page_size <= 0)
            fail("phone label page size");
        uint32_t instructions[3];
        for (size_t i = 0; i < 3; i++)
            instructions[i] = *reinterpret_cast<uint32_t *>(native_base + offsets[i]);
        const uint32_t expected[] = {0x953d2f4a, 0x9505137c, 0x95051191};
        bool original = true, prepared = true;
        for (unsigned i = 0; i < 3; i++) {
            original &= instructions[i] == expected[i];
            prepared &= instructions[i] == 0xd503201f;
        }
        if (!original && !prepared)
            fail("phone label rectangle instruction");
        if (original)
            for (auto offset : offsets) {
                auto *instruction = reinterpret_cast<uint32_t *>(native_base + offset);
                auto *page = reinterpret_cast<void *>(reinterpret_cast<uintptr_t>(instruction) &
                                                      ~(uintptr_t(page_size) - 1));
                if (mprotect(page, page_size, PROT_READ | PROT_WRITE))
                    fail("phone label code write");
                *instruction = 0xd503201f;
                __builtin___clear_cache(reinterpret_cast<char *>(instruction),
                                        reinterpret_cast<char *>(instruction + 1));
                if (mprotect(page, page_size, PROT_READ | PROT_EXEC))
                    fail("phone label code protection");
            }
        std::fprintf(stderr, "Phone label prefab rectangles preserved paths=3\n");
    }
    if (!original_show || !original_execute)
        fail("phone hook code version");
    enabled = true;
}
} // namespace PhoneApps
