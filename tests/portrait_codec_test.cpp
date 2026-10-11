#include "astcenc.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>

extern "C" void *dave_portrait_begin();
extern "C" int dave_portrait_encode(void *, const uint8_t *, size_t, unsigned, unsigned, uint8_t *,
                                    size_t);
extern "C" void dave_portrait_finish(void *);

static bool roundtrip(void *encoder, astcenc_context *decoder, uint8_t color) {
    std::array<uint8_t, 16 * 16 * 4> pixels;
    for (size_t i = 0; i < pixels.size(); i += 4) {
        pixels[i] = color;
        pixels[i + 1] = 91;
        pixels[i + 2] = 178;
        pixels[i + 3] = 128;
    }
    const auto original = pixels;
    std::array<uint8_t, 256> blocks{};
    if (dave_portrait_encode(encoder, pixels.data(), pixels.size(), 16, 16, blocks.data(),
                             blocks.size()) != 0 ||
        pixels != original)
        return false;
    std::array<uint8_t, 1024> decoded{};
    void *planes[]{decoded.data()};
    astcenc_image image{16, 16, 1, ASTCENC_TYPE_U8, planes};
    const astcenc_swizzle swizzle{ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};
    if (astcenc_decompress_image(decoder, blocks.data(), blocks.size(), &image, &swizzle, 0) !=
        ASTCENC_SUCCESS)
        return false;
    for (size_t i = 0; i < decoded.size(); ++i)
        if (std::abs(int(decoded[i]) - int(original[i])) > 2)
            return false;
    return astcenc_decompress_reset(decoder) == ASTCENC_SUCCESS;
}

int main() {
    void *encoder = dave_portrait_begin();
    if (!encoder)
        return 1;
    std::array<uint8_t, 64> pixels{};
    std::array<uint8_t, 16> blocks;
    blocks.fill(0xa5);
    const auto before = blocks;
    const bool invalid =
        dave_portrait_encode(nullptr, pixels.data(), 64, 4, 4, blocks.data(), 16) != 0 &&
        dave_portrait_encode(encoder, pixels.data(), 64, 0, 4, blocks.data(), 16) != 0 &&
        dave_portrait_encode(encoder, pixels.data(), 63, 4, 4, blocks.data(), 16) != 0 &&
        dave_portrait_encode(encoder, pixels.data(), 64, 4, 4, blocks.data(), 15) != 0 &&
        dave_portrait_encode(encoder, pixels.data(), 64, 4097, 4, blocks.data(), 16) != 0 &&
        blocks == before;
    astcenc_config config{};
    astcenc_context *decoder = nullptr;
    if (astcenc_config_init(ASTCENC_PRF_LDR, 4, 4, 1, 0,
                            ASTCENC_FLG_DECOMPRESS_ONLY | ASTCENC_FLG_USE_DECODE_UNORM8,
                            &config) != ASTCENC_SUCCESS ||
        astcenc_context_alloc(&config, 1, &decoder, nullptr) != ASTCENC_SUCCESS) {
        dave_portrait_finish(encoder);
        return 1;
    }
    const bool valid =
        invalid && roundtrip(encoder, decoder, 36) && roundtrip(encoder, decoder, 213);
    astcenc_context_free(decoder);
    dave_portrait_finish(encoder);
    dave_portrait_finish(nullptr);
    std::fprintf(stderr, "Portrait codec: %s\n", valid ? "passed" : "failed");
    return valid ? 0 : 1;
}
