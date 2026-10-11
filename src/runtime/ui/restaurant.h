#pragma once
#include "geometry.h"
#include "../managed/arm64_hook.h"

namespace RestaurantUI {
using Show = void (*)(void*, void*, int, bool, void*);
inline Show original_show;

inline void show(void* self, void* parent, int recipe, bool top, void* info) {
    original_show(self, parent, recipe, top, info);
    const auto width = UI::screen_dimension("get_width");
    const auto height = UI::screen_dimension("get_height");
    if (width <= 0 || height <= 0) Managed::fail("restaurant display dimensions");
    if (static_cast<int64_t>(width) * 2 > static_cast<int64_t>(height) * 3) return;
    auto rect = UI::transform(self);
    auto anchor = UI::property<UI::Vector2>(rect, "get_anchorMin");
    auto pivot = UI::property<UI::Vector2>(rect, "get_pivot");
    auto position = UI::property<UI::Vector2>(rect, "get_anchoredPosition");
    anchor.x = 0;
    pivot.x = 1;
    position.x = -5;
    UI::set_property(rect, "set_anchorMin", anchor);
    UI::set_property(rect, "set_anchorMax", anchor);
    UI::set_property(rect, "set_pivot", pivot);
    UI::set_property(rect, "set_anchoredPosition", position);
}

inline void install(Managed::Lookup lookup) {
    Managed::lookup = lookup;
    const auto base = reinterpret_cast<uintptr_t>(Managed::api<void* (*)()>("il2cpp_init")) - 0x5bd45b4;
    const uint32_t expected[]{0x6dbc23e9, 0xf9000bfe, 0xa90257f6, 0xa9034ff4};
    original_show = reinterpret_cast<Show>(Arm64Hook::install(base + 0x72eb62c, expected, reinterpret_cast<void*>(show)));
    if (!original_show) Managed::fail("restaurant preview hook");
}
}
