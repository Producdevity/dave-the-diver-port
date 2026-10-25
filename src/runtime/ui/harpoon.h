#pragma once
#include "phone_apps.h"

namespace HarpoonUI {
using namespace Managed;
struct Panel {
    const char* asset;
    const char* name;
    size_t offset;
    bool active;
};
inline constexpr Panel panels[] = {
    {"portmaster/harpoon/0", "ElectricFightPanel", 0x30, true},
    {"portmaster/harpoon/1", "PoisonFightPanel", 0x38, true},
    {"portmaster/harpoon/2", "HarpoonStickQTE", 0x40, false},
    {"portmaster/harpoon/3", "HarpoonCommandQTE", 0x48, false},
};
inline std::string bundle_path;
using Show = void (*)(void*, void*, void*);
inline Show original_electric, original_poison, original_stick;
inline void (*original_command)(void*, int, void*, void*, void*);

inline void load(void* self, unsigned index) {
    if (!self || index >= std::size(panels))
        fail("harpoon panel index");
    const auto& panel = panels[index];
    auto slot = reinterpret_cast<void**>(static_cast<char*>(self) + panel.offset);
    if (*slot)
        return;
    PhoneApps::initialize();
    AssetLeases::Root owner_root(self);
    auto parent = PhoneApps::transform(self);
    void* child_args[] = {PhoneApps::string(panel.name)};
    if (call(method(PhoneApps::transform_type, "Find", 1), parent, child_args))
        fail("harpoon panel binding");
    auto bundle_type = type("UnityEngine.AssetBundleModule", "UnityEngine", "AssetBundle");
    auto all = call(method(bundle_type, "GetAllLoadedAssetBundles_Native", 0), nullptr);
    AssetLeases::Root all_root(all);
    void* bundle = nullptr;
    void* contains[] = {PhoneApps::string(panel.asset)};
    for (size_t i = 0; i < length(all); ++i) {
        auto candidate = entries(all)[i];
        auto matches = call(method(bundle_type, "Contains", 1), candidate, contains);
        if (*static_cast<bool*>(SceneObjects::unbox(matches))) {
            if (bundle)
                fail("duplicate harpoon bundle");
            bundle = candidate;
        }
    }
    bool reopened = false;
    if (!bundle) {
        void* file_args[] = {PhoneApps::string(bundle_path.c_str())};
        auto request = call(signature(bundle_type, "LoadFromFileAsync", {"String"}), nullptr, file_args);
        AssetLeases::Root request_root(request);
        bundle = call(method(type("UnityEngine.AssetBundleModule", "UnityEngine", "AssetBundleCreateRequest"),
                             "get_assetBundle", 0), request);
        if (!bundle)
            fail("harpoon bundle load");
        reopened = true;
    }
    AssetLeases::Root bundle_root(bundle);
    void* asset_args[] = {PhoneApps::string(panel.asset), boxedType(PhoneApps::gameobject_type)};
    auto prefab = call(signature(bundle_type, "LoadAsset", {"String", "Type"}), bundle, asset_args);
    AssetLeases::Root prefab_root(prefab);
    bool world = false;
    void* clone_args[] = {prefab, parent, &world};
    auto clone = call(PhoneApps::instantiate, nullptr, clone_args);
    AssetLeases::Root clone_root(clone);
    void* name_args[] = {PhoneApps::string(panel.name)};
    call(method(PhoneApps::object_type, "set_name", 1), clone, name_args);
    PhoneApps::active(clone, panel.active);
    // The original Awake only refreshes the five child-component references.
    call(method(klass(self), "Awake", 0), self);
    void* text_args[] = {clone};
    call(method(type("Assembly-CSharp", "", "ObjectUtils"), "ResetTextAndFontInChildrens", 1), nullptr, text_args);
    if (!*slot)
        fail("harpoon component binding");
    if (reopened) {
        bool destroy = false;
        void* args[] = {&destroy};
        call(method(bundle_type, "Unload", 1), bundle, args);
    }
}
inline void electric(void* self, void* action, void* info) {
    load(self, 0);
    original_electric(self, action, info);
}
inline void poison(void* self, void* action, void* info) {
    load(self, 1);
    original_poison(self, action, info);
}
inline void stick(void* self, void* action, void* info) {
    load(self, 2);
    original_stick(self, action, info);
}
inline void command(void* self, int mode, void* sequence, void* action, void* info) {
    load(self, 3);
    original_command(self, mode, sequence, action, info);
}
inline void install(Lookup lookup, const char* asset_root) {
    bundle_path = std::string(asset_root) + "/aa/Android/2d89176e3c1ff855b792cf7922800ac1.bundle";
    const auto base = reinterpret_cast<uintptr_t>(lookup("il2cpp_init")) - 0x5bd45b4;
    const uint32_t electric_code[] = {0xaa0003e8, 0xf9401800, 0x52800029, 0xb9005109};
    const uint32_t poison_code[] = {0xa9bf4ffe, 0xaa0003f3, 0xf9401c00, 0x52800048};
    const uint32_t stick_code[] = {0xf81d0ffe, 0xa90157f6, 0xa9024ff4, 0xaa0103f3};
    const uint32_t command_code[] = {0xf81c0ffe, 0xa9015ff8, 0xa90257f6, 0xa9034ff4};
    original_electric = reinterpret_cast<Show>(
        Arm64Hook::install(base + 0x6ec9db8, electric_code, reinterpret_cast<void*>(electric)));
    original_poison = reinterpret_cast<Show>(
        Arm64Hook::install(base + 0x6ec9dd8, poison_code, reinterpret_cast<void*>(poison)));
    original_stick = reinterpret_cast<Show>(
        Arm64Hook::install(base + 0x6eca120, stick_code, reinterpret_cast<void*>(stick)));
    original_command = reinterpret_cast<decltype(original_command)>(
        Arm64Hook::install(base + 0x6eca544, command_code, reinterpret_cast<void*>(command)));
    if (!original_electric || !original_poison || !original_stick || !original_command)
        fail("harpoon UI hook ABI");
}
}
