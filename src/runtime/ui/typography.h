#pragma once
#include "../managed/api.h"
#include "../managed/arm64_hook.h"
#include <cstdlib>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

namespace Typography {
using Font = void* (*)(void*, int, void*);
inline Font original_font;
inline uintptr_t (*weak)(void*, bool);
inline void* (*target)(uintptr_t);
inline void (*release)(uintptr_t);
struct Scale { uintptr_t weak; float applied; };
inline std::map<void*, Scale> configured;
inline std::mutex mutex;

inline void* font(void* self, int type, void* info) {
    auto result = original_font(self, type, info);
    if (!result) return result;
    auto data = *reinterpret_cast<void**>(static_cast<char*>(result) + 104);
    if (!data) return result;
    std::lock_guard<std::mutex> lock(mutex);
    auto& entry = configured[data];
    auto value = reinterpret_cast<float*>(static_cast<char*>(data) + 16);
    if (entry.weak && target(entry.weak) != data) { release(entry.weak); entry = {}; }
    if (!entry.weak || *value != entry.applied) {
        const auto before = *value;
        if (!(before > 0 && before < 4)) Managed::fail("shared font scale");
        if (!entry.weak) entry.weak = weak(data, false);
        if (!entry.weak) Managed::fail("shared font weak reference");
        *value = entry.applied = before * 1.5f;
    }
    return result;
}

inline bool dialogue_sizes(std::u16string& value) {
    bool changed = false;
    for (size_t pos = 0; (pos = value.find(u"<size=", pos)) != std::u16string::npos; pos += 6) {
        auto end = pos + 6;
        unsigned size = 0;
        while (end < value.size() && value[end] >= u'0' && value[end] <= u'9' && end - pos < 10)
            size = size * 10 + value[end++] - u'0';
        if (end < value.size() && value[end] == u'>' && end > pos + 6 && size >= 8 && size < 48) {
            value.replace(pos + 6, end - pos - 6, u"48");
            changed = true;
        }
    }
    return changed;
}

inline void (*original_text)(void*, void*, void*);
inline void* (*object_name)(void*, void*);
inline void* (*new_string)(const uint16_t*, int);
inline void* text(void* self, void* source) {
    if (!source) return source;
    const auto length = *reinterpret_cast<int*>(static_cast<char*>(source) + 16);
    if (length < 7 || length > 16384) return source;
    auto input = reinterpret_cast<const char16_t*>(static_cast<char*>(source) + 20);
    if (std::u16string_view(input, length).find(u"<size=") == std::u16string_view::npos) return source;
    auto name = object_name(self, nullptr);
    constexpr char16_t body[] = u"VisualizerImageText";
    if (!name || *reinterpret_cast<int*>(static_cast<char*>(name) + 16) != std::size(body) - 1 ||
        std::memcmp(static_cast<char*>(name) + 20, body, sizeof(body) - 2)) return source;
    std::u16string value(input, length);
    if (!dialogue_sizes(value)) return source;
    return new_string(reinterpret_cast<const uint16_t*>(value.data()), int(value.size()));
}

inline void set_text(void* self, void* source, void* info) {
    original_text(self, text(self, source), info);
}

inline void install(Managed::Lookup lookup) {
    if (!std::getenv("DAVE_FONT_SCALE")) return;
    Managed::lookup = lookup;
    const auto base = reinterpret_cast<uintptr_t>(Managed::api<void* (*)()>("il2cpp_init")) - 0x556d93c;
    object_name = reinterpret_cast<decltype(object_name)>(base + 0xbaa9c84);
    new_string = Managed::api<decltype(new_string)>("il2cpp_string_new_utf16");
    weak = Managed::api<decltype(weak)>("il2cpp_gchandle_new_weakref");
    target = Managed::api<decltype(target)>("il2cpp_gchandle_get_target");
    release = Managed::api<decltype(release)>("il2cpp_gchandle_free");
    const uint32_t text_expected[]{0xf81e0ffe, 0xa9014ff4, 0x39438008, 0xaa0003f3};
    original_text = reinterpret_cast<decltype(original_text)>(Arm64Hook::install(base + 0xb92e74c, text_expected, reinterpret_cast<void*>(set_text)));
    if (!original_text) Managed::fail("dialogue text hook");
    const uint32_t font_expected[]{0xd10183ff, 0xf9001bfe, 0xa90457f6, 0xa9054ff4};
    original_font = reinterpret_cast<Font>(Arm64Hook::install(base + 0x5c2b310, font_expected, reinterpret_cast<void*>(font)));
    if (!original_font) Managed::fail("shared font hook");
}
}
