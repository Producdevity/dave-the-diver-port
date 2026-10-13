#include "../src/runtime/graphics/texture_formats.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

static bool swizzle = true;
static int alpha_result = 8, red_result = 5;
static unsigned calls;
static int device;
static bool expected_conversion;

extern "C" bool dave_graphics_texture_swizzle_supported() { return swizzle; }

static int find(const void* caps, int format, int, bool conversion) {
    assert(caps == &device && conversion == expected_conversion);
    ++calls;
    if (format == TextureFormats::alpha_unorm)
        return alpha_result;
    if (format == TextureFormats::red_unorm)
        return red_result;
    return format;
}

int main() {
    TextureFormats::original = find;
    for (bool conversion : {false, true}) {
        expected_conversion = conversion;
        assert(TextureFormats::select(&device, 54, 1, conversion) == 54);
        swizzle = false;
        assert(TextureFormats::select(&device, 54, 1, conversion) == 8);
        swizzle = true;
        red_result = 8;
        assert(TextureFormats::select(&device, 54, 1, conversion) == 8);
        red_result = 5;
        for (int result : {0, 5, 9, 54}) {
            alpha_result = result;
            calls = 0;
            assert(TextureFormats::select(&device, 54, 1, conversion) == result && calls == 1);
        }
        alpha_result = 8;
        for (int format = 0; format < 152; ++format)
            for (int usage : {0, 2, 4, 8, 16, 32, 64, 128, 256}) {
                calls = 0;
                assert(TextureFormats::select(&device, format, usage, conversion) ==
                       (format == 54 ? alpha_result : format == 5 ? red_result : format));
                assert(calls == 1);
            }
        calls = 0;
        assert(TextureFormats::select(&device, 8, 1, conversion) == 8 && calls == 1);
    }
    std::puts("PASS alpha sampling, unsupported contexts and formats, original fallbacks and other usages");
}
