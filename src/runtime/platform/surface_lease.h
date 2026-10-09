#pragma once
#include <cstddef>

class SurfaceLease {
    bool acquired = false;
    size_t bindings = 0;
public:
    bool valid() const { return acquired || bindings; }
    bool canBind() const { return acquired; }
    size_t bindingCount() const { return bindings; }
    bool acquire() {
        if (valid()) return false;
        acquired = true;
        return true;
    }
    bool destroy() {
        if (!valid()) return false;
        acquired = false;
        return true;
    }
    bool changeBinding(bool previous, bool current) {
        if ((previous && !bindings) || (current && !acquired)) return false;
        if (previous) --bindings;
        if (current) ++bindings;
        return true;
    }
};
