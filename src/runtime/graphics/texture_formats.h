#pragma once
#include "../managed/api.h"
#include "../managed/arm64_hook.h"

extern "C" bool dave_graphics_texture_swizzle_supported();

namespace TextureFormats {
using FindUpload = int (*)(const void*, int, int, bool);
inline FindUpload original;
constexpr int alpha_unorm = 54, red_unorm = 5, rgba_unorm = 8, sample_usage = 1;

inline int select(const void* caps, int format, int usage, bool conversion) {
    const auto result = original(caps, format, usage, conversion);
    if (format == alpha_unorm && usage == sample_usage && result == rgba_unorm &&
        dave_graphics_texture_swizzle_supported() &&
        original(caps, red_unorm, usage, conversion) == red_unorm)
        // GLES 3 stores alpha in R8; Unity already applies the alpha-channel swizzle.
        return alpha_unorm;
    return result;
}

inline void install(uintptr_t base) {
    const uint32_t expected[]{0xa9bd5ffe, 0xa90157f6, 0xa9024ff4, 0x2a0303f7};
    original = reinterpret_cast<FindUpload>(
        Arm64Hook::install(base + 0x7c5bd4, expected, reinterpret_cast<void*>(select)));
    if (!original)
        Managed::fail("texture upload format ABI");
}
}
