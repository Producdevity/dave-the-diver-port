#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>

namespace Catalogue {
struct Reader {
    const unsigned char *data;
    size_t size;

    const unsigned char *span(size_t offset, size_t count) const {
        return data && offset <= size && count <= size - offset ? data + offset : nullptr;
    }

    template <class T> bool read(size_t offset, T &value) const {
        auto bytes = span(offset, sizeof(T));
        if (!bytes)
            return false;
        std::memcpy(&value, bytes, sizeof(T));
        return true;
    }

    bool text(uint32_t id, std::u16string &result, char16_t separator = 0, unsigned depth = 0) const {
        if (depth > 64 || id == UINT32_MAX)
            return false;
        const size_t offset = id & 0x3fffffff;
        if (separator && (id & 0x40000000)) {
            uint32_t head, tail;
            if (!read(offset, head) || !read(offset + 4, tail))
                return false;
            std::u16string suffix;
            if (!text(head, suffix, 0, depth + 1))
                return false;
            if (tail == UINT32_MAX) {
                result = std::move(suffix);
                return true;
            }
            if (!text(tail | 0x40000000, result, separator, depth + 1))
                return false;
            result += separator;
            result += suffix;
            return true;
        }
        uint32_t count;
        if (offset < 4 || !read(offset - 4, count))
            return false;
        auto bytes = span(offset, count);
        if (!bytes)
            return false;
        if (id & 0x80000000) {
            if (count % 2)
                return false;
            result.resize(count / 2);
            if (count)
                std::memcpy(result.data(), bytes, count);
        } else {
            result.clear();
            result.reserve(count);
            for (uint32_t i = 0; i < count; ++i) {
                if (bytes[i] > 127)
                    return false;
                result += char16_t(bytes[i]);
            }
        }
        return true;
    }

    bool key(size_t offset, std::u16string &result) const {
        uint32_t object, id;
        uint16_t separator;
        return span(offset, 8) && read(offset + 4, object) && read(object, id) && read(size_t(object) + 4, separator) &&
               text(id, result, separator);
    }
};

inline uint64_t hash(const char16_t *text, size_t size) {
    uint64_t value = 14695981039346656037ull;
    for (size_t i = 0; i < size; ++i) {
        value ^= uint16_t(text[i]);
        value *= 1099511628211ull;
    }
    return value;
}
} // namespace Catalogue
