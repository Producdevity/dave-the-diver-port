#include "astcenc.h"
#include <cstddef>
#include <cstdint>

namespace {
struct Codec {
    astcenc_context *decoder = nullptr, *encoder = nullptr;
};
const astcenc_swizzle rgba{ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};
}

extern "C" void *dave_texture_codec_begin(unsigned block, bool srgb) {
    const auto profile = srgb ? ASTCENC_PRF_LDR_SRGB : ASTCENC_PRF_LDR;
    astcenc_config decode{}, encode{};
    if (astcenc_config_init(profile, block, block, 1, ASTCENC_PRE_FASTEST,
                            ASTCENC_FLG_USE_DECODE_UNORM8 | ASTCENC_FLG_DECOMPRESS_ONLY, &decode) != ASTCENC_SUCCESS ||
        astcenc_config_init(profile, block, block, 1, ASTCENC_PRE_FASTEST, ASTCENC_FLG_USE_DECODE_UNORM8, &encode) !=
            ASTCENC_SUCCESS)
        return nullptr;
    auto codec = new Codec;
    if (astcenc_context_alloc(&decode, 1, &codec->decoder, nullptr) != ASTCENC_SUCCESS ||
        astcenc_context_alloc(&encode, 1, &codec->encoder, nullptr) != ASTCENC_SUCCESS) {
        if (codec->decoder)
            astcenc_context_free(codec->decoder);
        delete codec;
        return nullptr;
    }
    return codec;
}

extern "C" int dave_texture_codec_decode(void *handle, const uint8_t *blocks, size_t size, unsigned width,
                                         unsigned height, uint8_t *rgba_out) {
    auto codec = static_cast<Codec *>(handle);
    void *planes[]{rgba_out};
    astcenc_image image{width, height, 1, ASTCENC_TYPE_U8, planes};
    if (!codec || astcenc_decompress_image(codec->decoder, blocks, size, &image, &rgba, 0) != ASTCENC_SUCCESS)
        return -1;
    return astcenc_decompress_reset(codec->decoder) == ASTCENC_SUCCESS ? 0 : -1;
}

extern "C" int dave_texture_codec_encode(void *handle, const uint8_t *rgba_in, unsigned width, unsigned height,
                                         uint8_t *blocks, size_t size) {
    auto codec = static_cast<Codec *>(handle);
    void *planes[]{const_cast<uint8_t *>(rgba_in)};
    astcenc_image image{width, height, 1, ASTCENC_TYPE_U8, planes};
    if (!codec || astcenc_compress_image(codec->encoder, &image, &rgba, blocks, size, 0) != ASTCENC_SUCCESS)
        return -1;
    return astcenc_compress_reset(codec->encoder) == ASTCENC_SUCCESS ? 0 : -1;
}

extern "C" void dave_texture_codec_finish(void *handle) {
    auto codec = static_cast<Codec *>(handle);
    if (!codec)
        return;
    astcenc_context_free(codec->decoder);
    astcenc_context_free(codec->encoder);
    delete codec;
}
