#pragma once
#include "api.h"
#include "arm64_hook.h"

// Decorative Spine skeletons such as seaweed keep FullUpdate while off-screen and rebuild their
// meshes every frame for nothing. EverythingExceptMesh still poses them each frame, and
// SkeletonRenderer.OnBecameVisible rebuilds the mesh before the frame that shows them.
namespace SpineVisibility {
constexpr int full_update = 3, everything_except_mesh = 2;
constexpr size_t update_mode_offset = 0x3c, invisible_mode_offset = 0x44;
inline void (*original_awake)(void *, void *);
inline bool layout_checked;
inline void awake(void *self, void *method) {
    if (!layout_checked) {
        auto renderer = Managed::type("spine-unity", "Spine.Unity", "SkeletonRenderer");
        auto offset = [renderer](const char *name) {
            auto f = Managed::api<void *(*)(void *, const char *)>("il2cpp_class_get_field_from_name")(renderer, name);
            return f ? Managed::api<size_t (*)(void *)>("il2cpp_field_get_offset")(f) : 0;
        };
        if (offset("updateMode") != update_mode_offset || offset("updateWhenInvisible") != invisible_mode_offset)
            Managed::fail("spine renderer layout");
        layout_checked = true;
    }
    auto mode = reinterpret_cast<int *>(static_cast<char *>(self) + invisible_mode_offset);
    if (*mode == full_update)
        *mode = everything_except_mesh;
    original_awake(self, method);
}
inline void install(Managed::Lookup resolve) {
    const auto base = reinterpret_cast<uintptr_t>(resolve("il2cpp_init")) - 0x5bd45b4;
    const uint32_t code[] = {0xa9bf4ffe, 0xf9400008, 0x2a1f03e1, 0x2a1f03e2};
    original_awake = reinterpret_cast<decltype(original_awake)>(
        Arm64Hook::install(base + 0xb973368, code, reinterpret_cast<void *>(awake)));
    if (!original_awake)
        Managed::fail("spine renderer ABI");
}
} // namespace SpineVisibility
