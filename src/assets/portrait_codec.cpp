#include "astcenc.h"
#include <cstddef>
#include <cstdint>

extern "C" void *dave_portrait_begin() {
    astcenc_config config{};
    if (astcenc_config_init(ASTCENC_PRF_LDR, 4, 4, 1, 80, ASTCENC_FLG_USE_DECODE_UNORM8, &config) !=
        ASTCENC_SUCCESS)
        return nullptr;
    astcenc_context *context = nullptr;
    if (astcenc_context_alloc(&config, 1, &context, nullptr) != ASTCENC_SUCCESS)
        return nullptr;
    return context;
}

extern "C" int dave_portrait_encode(void *handle, const uint8_t *rgba, size_t input_size,
                                    unsigned width, unsigned height, uint8_t *output,
                                    size_t output_size) {
    if (!handle || !rgba || !output || !width || !height || width > 4096 || height > 4096 ||
        input_size != size_t(width) * height * 4 ||
        output_size != size_t((width + 3) / 4) * ((height + 3) / 4) * 16)
        return -1;
    auto context = static_cast<astcenc_context *>(handle);
    void *planes[]{const_cast<uint8_t *>(rgba)};
    astcenc_image image{width, height, 1, ASTCENC_TYPE_U8, planes};
    const astcenc_swizzle swizzle{ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};
    if (astcenc_compress_image(context, &image, &swizzle, output, output_size, 0) !=
        ASTCENC_SUCCESS)
        return -1;
    return astcenc_compress_reset(context) == ASTCENC_SUCCESS ? 0 : -1;
}

extern "C" void dave_portrait_finish(void *handle) {
    if (handle)
        astcenc_context_free(static_cast<astcenc_context *>(handle));
}
