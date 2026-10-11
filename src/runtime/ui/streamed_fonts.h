#pragma once
#include "../managed/api.h"
#include "../managed/arm64_hook.h"
#include "font_sources.h"
#include <string>

namespace StreamedFonts {
inline int (*original)(void *, int, int, void *);
inline int (*from_file)(void *, int, int, void *);
inline void *(*name_of)(void *, void *);
inline void *(*string_new)(const char *);
inline const uint16_t *(*string_chars)(void *);
inline int (*string_length)(void *);
inline std::string directory;

inline int load(void *font, int size, int face, void *info) {
    if (!font)
        return original(font, size, face, info);
    auto name = name_of(font, nullptr);
    if (!name)
        return original(font, size, face, info);
    const auto count = string_length(name);
    const auto characters = string_chars(name);
    for (const auto &source : sources) {
        if (count != int(std::strlen(source.name)))
            continue;
        bool equal = true;
        for (int i = 0; i < count; ++i)
            if (characters[i] != uint8_t(source.name[i])) {
                equal = false;
                break;
            }
        if (equal) {
            const auto path = directory + "/" + source.file;
            return from_file(string_new(path.c_str()), size, face, nullptr);
        }
    }
    return original(font, size, face, info);
}

inline void install(Managed::Lookup lookup, const char *asset_root) {
    directory = std::string(asset_root) + "/fonts";
    const auto base = reinterpret_cast<uintptr_t>(lookup("il2cpp_init")) - 0x5bd45b4;
    from_file = reinterpret_cast<decltype(from_file)>(base + 0xc76faac);
    name_of = reinterpret_cast<decltype(name_of)>(base + 0xc682490);
    string_new = reinterpret_cast<decltype(string_new)>(lookup("il2cpp_string_new"));
    string_chars = reinterpret_cast<decltype(string_chars)>(lookup("il2cpp_string_chars"));
    string_length = reinterpret_cast<decltype(string_length)>(lookup("il2cpp_string_length"));
    if (!string_new || !string_chars || !string_length)
        Managed::fail("font string API");
    const uint32_t expected[] = { 0xa9bd5ffe, 0xa90157f6, 0xa9024ff4, 0xd000a5f6 };
    original = reinterpret_cast<decltype(original)>(
        Arm64Hook::install(base + 0xc76fda8, expected, reinterpret_cast<void *>(load)));
    if (!original)
        Managed::fail("font loading ABI");
}
} // namespace StreamedFonts
