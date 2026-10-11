#pragma once
#include "../managed/arm64_hook.h"
#include "../managed/scene_objects.h"
#include <algorithm>
#include <cstring>
#include <vector>

namespace NavigationTypes {
struct Point {
    float x, y, z;
};
struct Rect {
    int xmin, ymin, xmax, ymax;
};
inline int scalar(void *object, const char *name) {
    int value = 0;
    Managed::api<void (*)(void *, void *, void *)>("il2cpp_field_get_value")(
        object, Managed::field(object, name), &value);
    return value;
}
template <size_t N> inline void *hook(uintptr_t address, const uint32_t (&code)[N], void *target) {
    auto result = Arm64Hook::install(address, code, target);
    if (!result)
        Managed::fail("navigation hook ABI");
    return result;
}
} // namespace NavigationTypes
