#pragma once
#include "api.h"
#include <cstdio>

// The game lets one frame catch up 1 s of game time, so after a multi-second load or region stall the
// next frame runs up to 50 fixed physics steps and the world jumps ahead. Unity's default bound of
// 1/3 s keeps that frame short.
namespace TimeSettings {
inline void poll(unsigned frame) {
    if (frame % 300 != 150)
        return;
    constexpr float bound = 1.f / 3.f;
    auto time = Managed::type("UnityEngine.CoreModule", "UnityEngine", "Time");
    const auto value = Managed::call(Managed::method(time, "get_maximumDeltaTime", 0), nullptr);
    if (!value)
        Managed::fail("maximum delta time");
    const float current = *static_cast<float*>(Managed::api<void* (*)(void*)>("il2cpp_object_unbox")(value));
    if (current <= bound + 1e-4f)
        return;
    float applied = bound;
    void* args[] = {&applied};
    Managed::call(Managed::method(time, "set_maximumDeltaTime", 1), nullptr, args);
    std::fprintf(stderr, "Maximum delta time bounded frame=%u from=%.3f to=%.3f\n", frame, current, applied);
}
} // namespace TimeSettings
