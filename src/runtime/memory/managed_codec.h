#pragma once
#include "cold_codec.h"
struct ManagedPageCodec {
    static int compress(const char* source, char* target, int size, int capacity, bool cold,
                        unsigned char& codec) {
        if (size != 4096 || capacity < 4096)
            return -1;
        codec = 0;
        const int fast = LZ4_compress_default(source, target, size, capacity);
        if (!cold)
            return fast;
        char packed[4160];
        const int strong = ColdManagedCodec::compress(source, packed, sizeof packed);
        if (strong > 0 && (fast <= 0 || strong + 64 <= fast)) {
            std::memcpy(target, packed, strong);
            codec = 1;
            return strong;
        }
        return fast;
    }
    static int decode(const char* source, char* target, int size, int capacity, unsigned char codec) {
        if (capacity != 4096 || codec > 1)
            return -1;
        return ColdManagedCodec::decode(source, size, target, codec != 0);
    }
};
