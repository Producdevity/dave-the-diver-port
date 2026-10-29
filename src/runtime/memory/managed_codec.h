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
        const bool dictionary = ColdManagedCodec::dictionary_ready();
        const int strong = dictionary ? ColdManagedCodec::compress_dictionary(source, packed, sizeof packed)
                                      : ColdManagedCodec::compress(source, packed, sizeof packed);
        if (strong > 0 && (fast <= 0 || strong + 64 <= fast)) {
            std::memcpy(target, packed, strong);
            codec = dictionary ? 2 : 1;
            return strong;
        }
        return fast;
    }
    static unsigned char strongest() {
        return ColdManagedCodec::dictionary_ready() ? 2 : 1;
    }
    static int decode(const char* source, char* target, int size, int capacity, unsigned char codec) {
        if (capacity != 4096 || codec > 2)
            return -1;
        return ColdManagedCodec::decode(source, size, target, codec != 0, codec == 2);
    }
};
