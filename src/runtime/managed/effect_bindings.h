#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace EffectBindings {
struct Spec {
    std::string name, key;
    int count;
};

inline bool parse(const uint8_t *bytes, size_t length, std::vector<Spec> &output) {
    if (!bytes || length < 12 || length > 64 * 1024 || std::memcmp(bytes, "DDEFX001", 8))
        return false;
    const auto word = [&](size_t at) { return unsigned(bytes[at]) | unsigned(bytes[at + 1]) << 8; };
    const auto count = word(8) | word(10) << 16;
    if (!count || count > 512)
        return false;
    std::vector<Spec> entries;
    entries.reserve(count);
    std::set<std::string> names;
    size_t at = 12;
    for (unsigned i = 0; i < count; ++i) {
        if (length - at < 8)
            return false;
        const auto name_length = word(at), key_length = word(at + 2);
        const auto pool_count = word(at + 4) | word(at + 6) << 16;
        if (!name_length || name_length > 128 || !key_length || key_length > 2048 ||
            !pool_count || pool_count > 512)
            return false;
        at += 8;
        if (name_length + key_length > length - at)
            return false;
        for (size_t j = 0; j < name_length + key_length; ++j)
            if (bytes[at + j] < 32 || bytes[at + j] > 126)
                return false;
        Spec entry{std::string(reinterpret_cast<const char *>(bytes + at), name_length),
                   std::string(reinterpret_cast<const char *>(bytes + at + name_length), key_length),
                   int(pool_count)};
        const auto filename = entry.name + ".prefab";
        const auto slash = entry.key.find_last_of('/');
        if (entry.key.compare(0, 7, "Assets/") || slash == std::string::npos ||
            entry.key.substr(slash + 1) != filename || entry.key.find('\\') != std::string::npos ||
            entry.key.find("/../") != std::string::npos || !names.insert(entry.name).second)
            return false;
        entries.push_back(std::move(entry));
        at += name_length + key_length;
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
    std::vector<uint8_t> bytes(64 * 1024 + 1);
    const auto length = std::fread(bytes.data(), 1, bytes.size(), file);
    const bool complete = !std::ferror(file) && std::feof(file);
    const bool closed = std::fclose(file) == 0;
    return complete && closed && parse(bytes.data(), length, output);
}
} // namespace EffectBindings
