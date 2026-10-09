#include "memory_pressure.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

static void gameplay_working_set() {
    using MemoryPressure::gameplay;
    for (unsigned long available : {91UL, 88UL, 89UL, 87UL})
        assert(!gameplay.required(available * 1024, false));
    assert(gameplay.required(79UL * 1024, false));
    for (unsigned long available : {80UL, 88UL, 95UL})
        assert(gameplay.required(available * 1024, true));
    assert(!gameplay.required(96UL * 1024, true));
    assert(!gameplay.required(80UL * 1024, false));
    assert(gameplay.required(80UL * 1024 - 1, false));
    assert(gameplay.required(96UL * 1024 - 1, true));
    assert(gameplay.required(64UL * 1024, false));
}

static void scene_loading_reserve() {
    using MemoryPressure::loading;
    assert(loading.required(180UL * 1024, false));
    assert(loading.required(192UL * 1024 - 1, false));
    assert(!loading.required(192UL * 1024, false));
    assert(loading.required(224UL * 1024 - 1, true));
    assert(!loading.required(224UL * 1024, true));
    assert(loading.required(96UL * 1024, true));
}

int main() {
    gameplay_working_set();
    scene_loading_reserve();
    std::puts("PASS gameplay working set and scene loading memory thresholds");
}
