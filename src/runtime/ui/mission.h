#pragma once
#include "geometry.h"
#include "../managed/arm64_hook.h"

namespace MissionUI {
using Callback = void (*)(void*, void*);
inline Callback original_init, original_show;

inline void scale(void* self) {
    auto rect = UI::transform(self);
    const auto local = UI::property<UI::Vector3>(rect, "get_localScale");
    const auto displayed = UI::property<UI::Vector3>(rect, "get_lossyScale");
    if (local.x == 1 && local.y == 1 && local.z == 1 && displayed.x > 0 && displayed.x < 0.5f)
        UI::set_property(rect, "set_localScale", UI::Vector3{2, 2, 1});
}

inline void init(void* self, void* info) {
    original_init(self, info);
    scale(self);
}

inline void show(void* self, void* info) {
    original_show(self, info);
    scale(self);
}

inline void install(Managed::Lookup lookup) {
    Managed::lookup = lookup;
    const auto base = reinterpret_cast<uintptr_t>(Managed::api<void* (*)()>("il2cpp_init")) - 0x5bd45b4;
    const uint32_t init_expected[]{0xd10183ff, 0xa9016ffe, 0xa90267fa, 0xa9035ff8};
    original_init = reinterpret_cast<Callback>(Arm64Hook::install(base + 0x719d808, init_expected, reinterpret_cast<void*>(init)));
    if (!original_init) Managed::fail("mission initialization hook");
    const uint32_t show_expected[]{ 0xf81d0ffe, 0xa90157f6, 0xa9024ff4, 0xf0035374 };
    original_show = reinterpret_cast<Callback>(Arm64Hook::install(base + 0x719e33c, show_expected, reinterpret_cast<void*>(show)));
    if (!original_show) Managed::fail("mission visibility hook");
}
}
