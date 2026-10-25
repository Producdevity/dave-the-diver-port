#pragma once
#include "../managed/api.h"
#include "../managed/arm64_hook.h"

namespace UnityLog {
using Write = void (*)(int, int, const void*, uintptr_t);
inline Write original;
constexpr int warning = 2, information = 3, no_stacktrace = 1;

inline void write(int level, int options, const void* message, uintptr_t context) {
    if ((level == warning || level == information) && options == 0)
        options = no_stacktrace;
    original(level, options, message, context);
}

inline void install(uintptr_t base) {
    const uint32_t expected[] = {0xd101c3ff, 0xf90023fe, 0xa90557f6, 0xa9064ff4};
    original = reinterpret_cast<Write>(
        Arm64Hook::install(base + 0x5dfa10, expected, reinterpret_cast<void*>(write)));
    if (!original)
        Managed::fail("Unity log binding ABI");
}
}
