#pragma once
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
template <class Store> struct FreshPages {
    inline static uintptr_t addresses[Store::page_limit];
    inline static size_t count = 0, cursor = 0;
    struct Batch {
        size_t scanned = 0, compressed = 0;
        double milliseconds = 0;
    };
    static bool idle() { return cursor == count; }
    static bool schedule(const uintptr_t* input, size_t length) {
        if (!idle() || length > Store::page_limit || (!input && length))
            return false;
        if (length)
            std::memcpy(addresses, input, length * sizeof(uintptr_t));
        count = length;
        cursor = 0;
        return true;
    }
    static Batch poll() {
        Batch result;
        const auto started = std::chrono::steady_clock::now();
        while (cursor < count && result.scanned < 32) {
            auto address = addresses[cursor++];
            result.compressed += Store::compress_address(address);
            ++result.scanned;
            if (std::chrono::steady_clock::now() - started >= std::chrono::milliseconds(2))
                break;
        }
        result.milliseconds =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        return result;
    }
};
