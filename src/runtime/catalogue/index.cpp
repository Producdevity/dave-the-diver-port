#include "../managed/arm64_hook.h"
#include "reader.h"
#include "stream.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
namespace Catalogue::Index {
using namespace Managed;
static void *hook(uintptr_t address, const uint32_t *code, void *target) {
    auto original = Arm64Hook::install(address, code, target);
    if (!original)
        fail("unsupported catalogue index code or trampoline");
    return original;
}
struct Entry {
    uint64_t hash;
    uint32_t key, locations;
};
struct State {
    uintptr_t owner{};
    void *reader{};
    std::vector<Entry> entries;
    bool full{};
    unsigned inserted{};
};
static std::recursive_mutex mutex;
static std::vector<std::unique_ptr<State>> states;
static thread_local State *building;
static uintptr_t base;
static void *string_class;
static void (*original_ctor)(void *, void *, void *, int, void *, void *);
static void *(*original_array)(void *, uint32_t, bool, void *);
static bool (*original_locate)(void *, void *, void *, void **, void *);
static void *(*original_keys)(void *, void *);
static void *(*original_all)(void *, void *);
struct Buffer {
    const unsigned char *data;
    size_t size;
    std::shared_ptr<Stream::Mapping> mapped;
    explicit Buffer(void *reader) {
        mapped = Stream::find(reader);
        if (mapped) {
            size = mapped->size;
            data = mapped->data;
        } else {
            auto a = read(reader, "m_Buffer");
            size = length(a);
            data = static_cast<unsigned char *>(a) + 32;
        }
    }
    template <class T> T at(uint32_t p) const {
        if (p > size || sizeof(T) > size - p)
            fail("catalogue offset");
        T result;
        std::memcpy(&result, data + p, sizeof result);
        return result;
    }
    std::u16string key(uint32_t p) const {
        std::u16string result;
        if (!Reader{data, size}.key(p, result))
            fail("catalogue key encoding");
        return result;
    }
};
static void *decode(void *reader, uint32_t offset) {
    return reinterpret_cast<void *(*)(void *, uint32_t, bool, void *)>(base + 0xc4a1c18)(reader, offset, true, nullptr);
}
static bool equals(void *string, const std::u16string &expected) {
    if (klass(string) != string_class)
        return false;
    auto n = api<int (*)(void *)>("il2cpp_string_length")(string);
    return size_t(n) == expected.size() && !std::memcmp(api<const char16_t *(*)(void *)>("il2cpp_string_chars")(string),
                                                        expected.data(), expected.size() * 2);
}
static void *key_array(void *reader, uint32_t offset, bool cache, void *method_info) {
    auto array = Stream::array(original_array, reader, offset, cache, method_info);
    if (!building || building->reader != reader ||
        reinterpret_cast<uintptr_t>(__builtin_return_address(0)) - base != 0xbf0ca8c)
        return array;
    Buffer data(reader);
    auto n = length(array);
    if (!n || n > 300000)
        fail("catalogue keys count");
    auto raw = static_cast<unsigned char *>(array) + 32;
    building->entries.reserve(n);
    uint32_t type_id = 0;
    for (size_t i = 0; i < n; ++i) {
        uint32_t key, location;
        std::memcpy(&key, raw + i * 8, 4);
        std::memcpy(&location, raw + i * 8 + 4, 4);
        auto type = data.at<uint32_t>(key);
        if (i == 0)
            type_id = type;
        else if (type != type_id)
            fail("catalogue key serializer");
        auto text = data.key(key);
        if (i == 0) {
            auto original = decode(reader, key);
            if (!string_class)
                string_class = Managed::type("mscorlib", "System", "String");
            if (!equals(original, text))
                fail("catalogue key decode parity");
        }
        building->entries.push_back({hash(text.data(), text.size()), key, location});
    }
    std::sort(building->entries.begin(), building->entries.end(), [](auto a, auto b) { return a.hash < b.hash; });
    return api<void *(*)(void *, uintptr_t)>("il2cpp_array_new_specific")(klass(array), 0);
}
static void construct(void *self, void *id, void *reader, int limit, void *suffix, void *method_info) {
    auto state = std::make_unique<State>();
    state->reader = reader;
    auto previous = building;
    building = state.get();
    original_ctor(self, id, reader, limit, suffix, method_info);
    building = previous;
    if (state->entries.empty())
        fail("catalogue key array interception");
    state->owner = api<uintptr_t (*)(void *, bool)>("il2cpp_gchandle_new_weakref")(self, false);
    if (!state->owner)
        fail("catalogue locator lifetime");
    std::lock_guard<std::recursive_mutex> lock(mutex);
    states.push_back(std::move(state));
}
static State *state_for(void *self) {
    for (auto i = states.begin(); i != states.end();) {
        auto object = api<void *(*)(uintptr_t)>("il2cpp_gchandle_get_target")((*i)->owner);
        if (!object) {
            api<void (*)(uintptr_t)>("il2cpp_gchandle_free")((*i)->owner);
            i = states.erase(i);
            continue;
        }
        if (object == self)
            return i->get();
        ++i;
    }
    return nullptr;
}
static const Entry *find(State &state, void *key) {
    if (!key || klass(key) != string_class)
        return nullptr;
    auto chars = api<const char16_t *(*)(void *)>("il2cpp_string_chars")(key);
    auto n = api<int (*)(void *)>("il2cpp_string_length")(key);
    auto h = hash(chars, n);
    auto at =
        std::lower_bound(state.entries.begin(), state.entries.end(), h, [](auto a, uint64_t h) { return a.hash < h; });
    Buffer data(state.reader);
    for (; at != state.entries.end() && at->hash == h; ++at)
        if (equals(key, data.key(at->key)))
            return &*at;
    return nullptr;
}
static void add(void *dictionary, void *key, uint32_t location) {
    void *args[] = {key, &location};
    call(method(klass(dictionary), "Add", 2), dictionary, args);
}
static bool try_get(void *dictionary, void *key, uint32_t &location) {
    void *args[] = {key, &location};
    auto value = call(method(klass(dictionary), "TryGetValue", 2), dictionary, args);
    return *static_cast<bool *>(api<void *(*)(void *)>("il2cpp_object_unbox")(value));
}
static bool locate(void *self, void *key, void *type, void **locations, void *method_info) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    auto state = state_for(self);
    if (state && !state->full) {
        auto found = find(*state, key);
        auto dictionary = read(self, "keyData");
        uint32_t old = 0;
        auto present = key && try_get(dictionary, key, old);
        if (found && !present) {
            if (state->inserted >= 256) {
                call(method(klass(dictionary), "Clear", 0), dictionary);
                state->inserted = 0;
            }
            add(dictionary, key, found->locations);
            ++state->inserted;
        }
    }
    return original_locate(self, key, type, locations, method_info);
}
static void materialize(void *self) {
    auto state = state_for(self);
    if (!state || state->full)
        return;
    auto dictionary = read(self, "keyData");
    call(method(klass(dictionary), "Clear", 0), dictionary);
    Buffer data(state->reader);
    auto start = data.at<uint32_t>(8);
    auto bytes = data.at<uint32_t>(start - 4);
    if (bytes != state->entries.size() * 8)
        fail("catalogue enumeration count");
    for (uint32_t i = 0; i < bytes; i += 8)
        add(dictionary, decode(state->reader, data.at<uint32_t>(start + i)), data.at<uint32_t>(start + i + 4));
    state->full = true;
}
static void *keys(void *self, void *info) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    materialize(self);
    return original_keys(self, info);
}
static void *all(void *self, void *info) {
    std::lock_guard<std::recursive_mutex> lock(mutex);
    materialize(self);
    return original_all(self, info);
}
void install(Managed::Lookup resolve) {
    lookup = resolve;
    base = reinterpret_cast<uintptr_t>(resolve("il2cpp_init")) - 0x5bd45b4;
    const uint32_t ctor[] = {0xd102c3ff, 0xf9002bfe, 0xa9066ffc, 0xa90767fa};
    const uint32_t array[] = {0xd10143ff, 0xf9000bfe, 0xa9025ff8, 0xa90357f6};
    const uint32_t locate_code[] = {0xd10243ff, 0xf90023fe, 0xa90567fa, 0xa9065ff8};
    const uint32_t keys_code[] = { 0xf81e0ffe, 0xa9014ff4, 0xd000e894, 0xaa0003f3 };
    const uint32_t all_code[] = {0xd10383ff, 0xa9087bfd, 0xa9096ffc, 0xa90a67fa};
    original_ctor =
        reinterpret_cast<decltype(original_ctor)>(hook(base + 0xbf0c8dc, ctor, reinterpret_cast<void *>(construct)));
    original_array =
        reinterpret_cast<decltype(original_array)>(hook(base + 0x82d5fc8, array, reinterpret_cast<void *>(key_array)));
    original_locate = reinterpret_cast<decltype(original_locate)>(
        hook(base + 0xbf0e1c0, locate_code, reinterpret_cast<void *>(locate)));
    original_keys =
        reinterpret_cast<decltype(original_keys)>(hook(base + 0xbf0dcb8, keys_code, reinterpret_cast<void *>(keys)));
    original_all =
        reinterpret_cast<decltype(original_all)>(hook(base + 0xbf0dd38, all_code, reinterpret_cast<void *>(all)));
}
} // namespace Catalogue::Index
