#pragma once
#include "geometry.h"
#include "../managed/scene_objects.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>

// The dive HUD canvas matches a 2340-wide phone layout, so at 640x480 its weapon counters render
// at 4 px while the depth gauge and mission list cover a third of the screen.
namespace HudScale {
using namespace Managed;
struct Target {
    const char* root;
    const char* path;
    float factor;
};
inline constexpr Target targets[] = {
    {"MainCanvas(Clone)", "Panel/Mask/HUDRoot/ActionSwitchPanelUI", 1.8f},
    {"MainCanvas(Clone)", "Panel/Mask/HUDRoot/SubHelperUtilPanel/ItemGuagePanel", 1.4f},
    {"MainCanvas(Clone)", "Panel/Mask/HUDRoot/SubHelperUtilPanel/ItemTriggerPanel", 1.4f},
    {"MainCanvas(Clone)", "Panel/Mask/HUDRoot/MissionItemUI", 1.4f},
    {"MainCanvas(Clone)", "Panel/Mask/HUDRoot/PlayerStateInfoPanel/O2_GaugeBg", 0.75f},
    {"MainCanvas(Clone)", "Panel/Mask/HUDRoot/Mission/MissionHUD", 0.8f},
    {"LobbyMainCanvas", "Panel/MissionHudRoot/MissionHUD", 0.75f},
};
inline std::unordered_map<int, UI::Vector3> originals;

// Full effect at 640x480 (canvas scale 0.274 for the 2340-wide layout, 0.333 for 1920), none from
// roughly 720p up.
inline float applied(float factor, float canvas) {
    const float t = std::clamp((0.5f - canvas) / (0.5f - 0.333f), 0.f, 1.f);
    return 1.f + (factor - 1.f) * t;
}

inline void apply(void* root_transform, const Target& target) {
    void* args[] = {api<void* (*)(const char*)>("il2cpp_string_new")(target.path)};
    auto transform_type = type("UnityEngine.CoreModule", "UnityEngine", "Transform");
    auto element = call(method(transform_type, "Find", 1), root_transform, args);
    if (!element)
        return;
    const float canvas = UI::property<UI::Vector3>(root_transform, "get_lossyScale").x;
    if (!(canvas > 0.05f && canvas < 4.f))
        return;
    const float factor = applied(target.factor, canvas);
    const int id = *static_cast<int*>(SceneObjects::unbox(
        call(method(SceneObjects::object_type, "GetInstanceID", 0), element)));
    const auto local = UI::property<UI::Vector3>(element, "get_localScale");
    auto found = originals.find(id);
    if (found == originals.end()) {
        if (originals.size() > 256)
            originals.clear();
        found = originals.emplace(id, local).first;
    }
    const auto& original = found->second;
    const UI::Vector3 wanted{original.x * factor, original.y * factor, original.z};
    if (std::fabs(local.x - wanted.x) < 1e-4f && std::fabs(local.y - wanted.y) < 1e-4f)
        return;
    // The game resized it itself: take that as the new original.
    if (std::fabs(local.x - original.x) > 1e-4f || std::fabs(local.y - original.y) > 1e-4f) {
        found->second = local;
        UI::set_property(element, "set_localScale", UI::Vector3{local.x * factor, local.y * factor, local.z});
        return;
    }
    UI::set_property(element, "set_localScale", wanted);
}

inline void poll(unsigned frame) {
    if (frame % 30 != 15)
        return;
    SceneObjects::initialize();
    const char* current = nullptr;
    void* root = nullptr;
    for (const auto& target : targets) {
        if (!current || std::strcmp(current, target.root)) {
            current = target.root;
            void* args[] = {api<void* (*)(const char*)>("il2cpp_string_new")(target.root)};
            auto object = call(method(SceneObjects::gameobject_type, "Find", 1), nullptr, args);
            root = object ? call(method(SceneObjects::gameobject_type, "get_transform", 0), object) : nullptr;
        }
        if (root)
            apply(root, target);
    }
}
} // namespace HudScale
