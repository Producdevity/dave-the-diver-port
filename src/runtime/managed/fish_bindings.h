#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace FishBindings {
struct Spec {
    std::string path, asset;
    int kind, index;
};

inline bool parse(const uint8_t *bytes, size_t length, std::vector<Spec> &output) {
    if (!bytes || length < 12 || length > 1024 * 1024 || std::memcmp(bytes, "DDFISH01", 8))
        return false;
    const auto word = [&](size_t at) { return unsigned(bytes[at]) | unsigned(bytes[at + 1]) << 8; };
    const auto count = word(8) | word(10) << 16;
    if (!count || count > 8192)
        return false;
    std::vector<Spec> entries;
    entries.reserve(count);
    std::set<std::tuple<std::string, int, int>> seen;
    size_t at = 12;
    for (unsigned i = 0; i < count; ++i) {
        if (length - at < 8)
            return false;
        const auto path_length = word(at), key_length = word(at + 2);
        const int kind = bytes[at + 4];
        const auto raw_index = word(at + 6);
        const int index = raw_index < 32768 ? int(raw_index) : int(raw_index) - 65536;
        if (!path_length || path_length > 2048 || !key_length || key_length > 2048 || kind > 2 ||
            bytes[at + 5] || (kind == 0 ? index != -1 : index < 0))
            return false;
        at += 8;
        if (path_length + key_length > length - at)
            return false;
        for (size_t j = 0; j < path_length + key_length; ++j)
            if (bytes[at + j] < 32 || bytes[at + j] > 126)
                return false;
        Spec entry{std::string(reinterpret_cast<const char *>(bytes + at), path_length),
                   std::string(reinterpret_cast<const char *>(bytes + at + path_length), key_length), kind,
                   index};
        if (!seen.emplace(entry.path, entry.kind, entry.index).second)
            return false;
        entries.push_back(std::move(entry));
        at += path_length + key_length;
    }
    if (at != length)
        return false;
    output = std::move(entries);
    return true;
}

inline bool load(const char *path, std::vector<Spec> &output) {
    auto file = std::fopen(path, "rb");
    if (!file)
        return false;
    std::vector<uint8_t> bytes(1024 * 1024 + 1);
    const auto length = std::fread(bytes.data(), 1, bytes.size(), file);
    const bool complete = !std::ferror(file) && std::feof(file);
    const bool closed = std::fclose(file) == 0;
    return complete && closed && parse(bytes.data(), length, output);
}
} // namespace FishBindings
