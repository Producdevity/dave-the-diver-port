#include "stream.h"
#include "../managed/arm64_hook.h"
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <type_traits>
#include <vector>
namespace Catalogue::Stream {
using namespace Managed;
static void *hook(uintptr_t address, const uint32_t *code, void *target) {
    auto original = Arm64Hook::install(address, code, target);
    if (!original)
        fail("unsupported catalogue code or trampoline");
    return original;
}
static void redirect(uintptr_t address, const uint32_t *expected, void *target) {
    if (std::memcmp(reinterpret_cast<void *>(address), expected, 16))
        fail("catalogue export code version");
    auto raw = sysconf(_SC_PAGESIZE);
    if (raw <= 0 || (raw & (raw - 1)))
        fail("catalogue export page size");
    auto page_size = size_t(raw);
    auto page = address & ~(page_size - 1);
    auto span = ((address + 16 + page_size - 1) & ~(page_size - 1)) - page;
    if (mprotect(reinterpret_cast<void *>(page), span, PROT_READ | PROT_WRITE))
        fail("catalogue export write");
    const uint32_t jump[] = {0x58000050, 0xd61f0200};
    std::memcpy(reinterpret_cast<void *>(address), jump, 8);
    std::memcpy(reinterpret_cast<void *>(address + 8), &target, 8);
    __builtin___clear_cache(reinterpret_cast<char *>(address), reinterpret_cast<char *>(address + 16));
    if (mprotect(reinterpret_cast<void *>(page), span, PROT_READ | PROT_EXEC))
        fail("catalogue export execute");
}
static uintptr_t base;
static std::string asset_root;
Mapping::~Mapping() {
    if (data)
        munmap(const_cast<unsigned char *>(data), size);
    if (owner)
        api<void (*)(uintptr_t)>("il2cpp_gchandle_free")(owner);
}
static std::recursive_mutex mutex;
static std::vector<std::shared_ptr<Mapping>> readers;
std::shared_ptr<Mapping> find(void *reader) {
    std::lock_guard<std::recursive_mutex> guard(mutex);
    for (auto i = readers.begin(); i != readers.end();) {
        auto target = api<void *(*)(uintptr_t)>("il2cpp_gchandle_get_target")((*i)->owner);
        if (!target) {
            i = readers.erase(i);
            continue;
        }
        if (target == reader)
            return *i;
        ++i;
    }
    return {};
}
static void *(*original_buffer)(void *, void *);
static void *buffer(void *reader, void *info) {
    auto mapping = find(reader);
    auto value = original_buffer(reader, info);
    if (!mapping || length(value) == mapping->size)
        return value;
    value = api<void *(*)(void *, uintptr_t)>("il2cpp_array_new_specific")(klass(value), mapping->size);
    if (!value)
        fail("catalogue buffer materialization");
    std::memcpy(static_cast<char *>(value) + 32, mapping->data, mapping->size);
    set(reader, "m_Buffer", value);
    return value;
}
static const unsigned char *slice(const Mapping &mapping, uint32_t offset, size_t count) {
    if (offset > mapping.size || count > mapping.size - offset)
        return nullptr;
    return mapping.data + offset;
}
static void (*original_init)(void *, void *, int, void *, void *);
static void init(void *reader, void *bytes, int capacity, void *adapters, void *info) {
    original_init(reader, bytes, capacity, adapters, info);
    if (!bytes || length(bytes) < 1048576)
        return;

    auto path = asset_root + "/aa/catalog.bin";
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        fail("catalogue source open");
    struct stat st{};
    if (fstat(fd, &st) || st.st_size <= 0) {
        close(fd);
        fail("catalogue source stat");
    }
    if (size_t(st.st_size) != length(bytes)) {
        close(fd);
        return;
    }
    auto p = mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (p == MAP_FAILED)
        fail("catalogue source mapping");
    if (std::memcmp(p, static_cast<char *>(bytes) + 32, st.st_size)) {
        munmap(p, st.st_size);
        return;
    }
    auto state = std::make_shared<Mapping>();
    state->size = st.st_size;
    state->data = static_cast<const unsigned char *>(p);
    state->owner = api<uintptr_t (*)(void *, bool)>("il2cpp_gchandle_new_weakref")(reader, false);
    if (!state->owner)
        fail("catalogue reader lifetime");
    {
        std::lock_guard<std::recursive_mutex> guard(mutex);
        readers.push_back(state);
    }
    {
        auto empty = api<void *(*)(void *, uintptr_t)>("il2cpp_array_new_specific")(klass(bytes), 0);
        if (!empty)
            fail("catalogue empty buffer");
        set(reader, "m_Buffer", empty);
    }
}
template <unsigned N> struct Words {
    uint32_t value[N];
};
template <uintptr_t Address, class T> struct Value {
    static inline T (*original)(void *, uint32_t, void *);
    static T read(void *reader, uint32_t offset, void *info) {
        auto state = find(reader);
        if (!state)
            return original(reader, offset, info);
        T value{};
        if (offset != UINT32_MAX) {
            auto p = slice(*state, offset, sizeof(T));
            if (!p) {
                buffer(reader, nullptr);
                return original(reader, offset, info);
            }
            if constexpr (std::is_same<T, bool>::value)
                value = *p != 0;
            else
                std::memcpy(&value, p, sizeof value);
        }
        return value;
    }
    static void install(const uint32_t *code) {
        original = reinterpret_cast<decltype(original)>(hook(base + Address, code, reinterpret_cast<void *>(read)));
    }
};
static void *context(void *method_info) {
    auto &p = *reinterpret_cast<void **>(static_cast<char *>(method_info) + 0x38);
    if (!p)
        reinterpret_cast<void (*)(void *)>(base + 0x559ff00)(method_info);
    if (!p)
        fail("catalogue generic context");
    return p;
}
static void *metadata(uintptr_t offset) {
    auto slot = *reinterpret_cast<void **>(base + offset);
    reinterpret_cast<void (*)(void *)>(base + 0x55669b4)(slot);
    return *static_cast<void **>(slot);
}
static bool cached(void *reader, uint32_t offset, void **value, void *info) {
    return reinterpret_cast<bool (*)(void *, uint32_t, void **, void *)>(*static_cast<void **>(info))(reader, offset,
                                                                                                      value, info);
}
static void cache(void *reader, uint32_t offset, void *value) {
    auto info = metadata(0xc6f7c80);
    reinterpret_cast<void (*)(void *, uint32_t, void *, void *)>(base + 0x85b3440)(static_cast<char *>(reader) + 0x20,
                                                                                   offset, value, info);
}
void *array(ArrayRead original, void *reader, uint32_t offset, bool keep, void *info) {
    auto state = find(reader);
    if (!state)
        return original(reader, offset, keep, info);
    if (offset == UINT32_MAX)
        return nullptr;
    auto ctx = static_cast<void **>(context(info));
    void *value = nullptr;
    auto p = offset >= 4 ? slice(*state, offset - 4, 4) : nullptr;
    if (!p) {
        buffer(reader, nullptr);
        return original(reader, offset, keep, info);
    }
    if (cached(reader, offset, &value, ctx[0]))
        return value;
    uint32_t bytes;
    std::memcpy(&bytes, p, 4);
    auto array_class = ctx[3];
    auto element = api<void *(*)(void *)>("il2cpp_class_get_element_class")(array_class);
    uint32_t alignment = 0;
    auto unit = api<int (*)(void *, uint32_t *)>("il2cpp_class_value_size")(element, &alignment);
    p = slice(*state, offset, bytes);
    if (!p || unit <= 0 || bytes % unit) {
        buffer(reader, nullptr);
        return original(reader, offset, keep, info);
    }
    value = api<void *(*)(void *, uintptr_t)>("il2cpp_array_new_specific")(array_class, bytes / unit);
    if (!value)
        fail("catalogue value array");
    std::memcpy(static_cast<char *>(value) + 32, p, bytes);
    if (keep)
        cache(reader, offset, value);
    return value;
}
static ArrayRead original_array;
static void *read_array(void *r, uint32_t o, bool c, void *i) { return array(original_array, r, o, c, i); }
static void (*original_shared_value)(void *, uint32_t, void *, void *);
static void shared_value(void *reader, uint32_t offset, void *output, void *info) {
    auto state = find(reader);
    if (!state) {
        original_shared_value(reader, offset, output, info);
        return;
    }
    auto c = *static_cast<void **>(context(info));
    uint32_t alignment = 0;
    auto size = api<int (*)(void *, uint32_t *)>("il2cpp_class_value_size")(c, &alignment);
    if (size < 0 || size > 4096)
        fail("catalogue shared value size");
    if (offset == UINT32_MAX)
        std::memset(output, 0, size);
    else {
        auto p = slice(*state, offset, size);
        if (!p) {
            buffer(reader, nullptr);
            original_shared_value(reader, offset, output, info);
            return;
        }
        std::memcpy(output, p, size);
    }
}
static void *(*original_string)(void *, uint32_t, void *, bool, void *);
static void *string(void *reader, uint32_t offset, void *encoding, bool keep, void *info) {
    auto state = find(reader);
    if (!state)
        return original_string(reader, offset, encoding, keep, info);
    auto p = offset >= 4 ? slice(*state, offset - 4, 4) : nullptr;
    if (!p) {
        buffer(reader, nullptr);
        return original_string(reader, offset, encoding, keep, info);
    }
    void *value = nullptr;
    if (cached(reader, offset, &value, metadata(0xc75b128)))
        return value;
    uint32_t size;
    std::memcpy(&size, p, 4);
    p = slice(*state, offset, size);
    if (!p) {
        buffer(reader, nullptr);
        return original_string(reader, offset, encoding, keep, info);
    }
    value =
        reinterpret_cast<void *(*)(void *, const void *, int, void *)>(base + 0xaa56cc0)(encoding, p, size, nullptr);
    if (!value)
        fail("catalogue string decode");
    if (keep)
        cache(reader, offset, value);
    return value;
}
static int (*original_string_length)(void *, uint32_t, void *, void *);
static int string_length(void *reader, uint32_t offset, void *encoding, void *info) {
    auto state = find(reader);
    if (!state)
        return original_string_length(reader, offset, encoding, info);
    auto p = offset >= 4 ? slice(*state, offset - 4, 4) : nullptr;
    if (!p) {
        buffer(reader, nullptr);
        return original_string_length(reader, offset, encoding, info);
    }
    uint32_t size;
    std::memcpy(&size, p, 4);
    p = slice(*state, offset, size);
    if (!p) {
        buffer(reader, nullptr);
        return original_string_length(reader, offset, encoding, info);
    }
    auto c = klass(encoding);
    auto fn = *reinterpret_cast<void **>(static_cast<char *>(c) + 0x2b8);
    auto mi = *reinterpret_cast<void **>(static_cast<char *>(c) + 0x2c0);
    auto result = reinterpret_cast<int (*)(void *, const void *, int, void *)>(fn)(encoding, p, size, mi);
    return result;
}
using ObjectArrayRead = void *(*)(void *, uint32_t, bool, bool, void *);
static ObjectArrayRead original_objects;
static void *object_array(void *reader, uint32_t offset, bool items, bool whole, void *array_class, void *cached_info,
                          void *item_info, void *reflection, int mode) {
    auto state = find(reader);
    if (!state)
        fail("catalogue object reader");
    if (offset == UINT32_MAX)
        return nullptr;
    void *result = nullptr;
    if (cached(reader, offset, &result, cached_info))
        return result;
    auto p = offset >= 4 ? slice(*state, offset - 4, 4) : nullptr;
    if (!p)
        fail("catalogue object array bounds");
    uint32_t bytes;
    std::memcpy(&bytes, p, 4);
    p = slice(*state, offset, bytes);
    if (!p || bytes % 4)
        fail("catalogue object array size");
    result = api<void *(*)(void *, uintptr_t)>("il2cpp_array_new_specific")(array_class, bytes / 4);
    if (!result)
        fail("catalogue object array allocation");
    auto held = api<uintptr_t (*)(void *, bool)>("il2cpp_gchandle_new")(result, false);
    if (!held)
        fail("catalogue object array lifetime");
    for (uint32_t i = 0; i < bytes / 4; ++i) {
        uint32_t id;
        std::memcpy(&id, p + i * 4, 4);
        void *value = nullptr;
        if (mode == 0)
            value = reinterpret_cast<void *(*)(void *, uint32_t, bool, void *)>(base + 0x7b8d734)(reader, id, items,
                                                                                                  item_info);
        else if (mode == 1)
            value = reinterpret_cast<void *(*)(void *, uint32_t, bool, void *)>(base + 0xb8d5f5c)(reader, id, items,
                                                                                                  nullptr);
        else
            value = reinterpret_cast<void *(*)(void *, void *, uint32_t, bool, void *)>(base + 0xb8d61d0)(
                reader, reflection, id, items, nullptr);
        arraySet(result, i, value);
    }
    if (whole)
        cache(reader, offset, result);
    api<void (*)(uintptr_t)>("il2cpp_gchandle_free")(held);
    return result;
}
static void *objects(void *reader, uint32_t offset, bool items, bool whole, void *info) {
    auto state = find(reader);
    if (!state)
        return original_objects(reader, offset, items, whole, info);
    auto ctx = static_cast<void **>(context(info));
    auto result = object_array(reader, offset, items, whole, ctx[2], ctx[0], ctx[3], nullptr, 0);
    return result;
}
static ObjectArrayRead original_untyped_objects;
static void *untyped_objects(void *reader, uint32_t offset, bool items, bool whole, void *info) {
    auto state = find(reader);
    if (!state)
        return original_untyped_objects(reader, offset, items, whole, info);
    auto result =
        object_array(reader, offset, items, whole, metadata(0xc64e8c8), metadata(0xc75b1b0), nullptr, nullptr, 1);
    return result;
}
static void *(*original_typed_objects)(void *, void *, uint32_t, bool, bool, void *);
static void *typed_objects(void *reader, void *type, uint32_t offset, bool items, bool whole, void *info) {
    auto state = find(reader);
    if (!state)
        return original_typed_objects(reader, type, offset, items, whole, info);
    auto result =
        object_array(reader, offset, items, whole, metadata(0xc64e8c8), metadata(0xc75b1b0), nullptr, type, 2);
    return result;
}
template <uintptr_t Address> struct ValueObjectArray {
    static inline ObjectArrayRead original;
    static void *read(void *reader, uint32_t offset, bool items, bool whole, void *info) {
        auto state = find(reader);
        if (!state)
            return original(reader, offset, items, whole, info);
        if (offset == UINT32_MAX)
            return nullptr;
        auto ctx = static_cast<void **>(context(info));
        void *result = nullptr;
        if (cached(reader, offset, &result, ctx[0]))
            return result;
        auto p = offset >= 4 ? slice(*state, offset - 4, 4) : nullptr;
        if (!p) {
            buffer(reader, nullptr);
            return original(reader, offset, items, whole, info);
        }
        uint32_t bytes;
        std::memcpy(&bytes, p, 4);
        p = slice(*state, offset, bytes);
        if (!p || bytes % 4) {
            buffer(reader, nullptr);
            return original(reader, offset, items, whole, info);
        }
        auto array_class = ctx[2];
        auto element = api<void *(*)(void *)>("il2cpp_class_get_element_class")(array_class);
        uint32_t alignment = 0;
        auto size = api<int (*)(void *, uint32_t *)>("il2cpp_class_value_size")(element, &alignment);
        if (size <= 0 || size > 4096)
            fail("catalogue object value layout");
        result = api<void *(*)(void *, uintptr_t)>("il2cpp_array_new_specific")(array_class, bytes / 4);
        auto held = api<uintptr_t (*)(void *, bool)>("il2cpp_gchandle_new")(result, false);
        if (!result || !held)
            fail("catalogue value object lifetime");
        for (uint32_t i = 0; i < bytes / 4; ++i) {
            uint32_t id;
            std::memcpy(&id, p + i * 4, 4);
            void *args[] = {&id, &items};
            auto value = call(ctx[3], reader, args);
            if (!value || klass(value) != element)
                fail("catalogue value object type");
            auto dest = static_cast<char *>(result) + 32 + size_t(i) * size;
            std::memcpy(dest, api<void *(*)(void *)>("il2cpp_object_unbox")(value), size);
            for (int o = 0; o < size; o += 8)
                reinterpret_cast<void (*)(void *, void *)>(base + 0x5566960)(dest + o, nullptr);
        }
        if (whole)
            cache(reader, offset, result);
        api<void (*)(uintptr_t)>("il2cpp_gchandle_free")(held);
        return result;
    }
};

using ProcessRead = int (*)(void *, uint32_t, void *, void *, bool, void *);
static ProcessRead original_process;
static int process_objects(void *reader, uint32_t offset, void *data, void *action, bool items, void *info) {
    auto state = find(reader);
    if (!state)
        return original_process(reader, offset, data, action, items, info);
    if (offset == UINT32_MAX)
        return 0;
    auto ctx = static_cast<void **>(context(info));
    auto p = offset >= 4 ? slice(*state, offset - 4, 4) : nullptr;
    if (!p)
        fail("catalogue process array bounds");
    uint32_t bytes;
    std::memcpy(&bytes, p, 4);
    p = slice(*state, offset, bytes);
    if (!p || bytes % 4)
        fail("catalogue process array size");
    for (uint32_t i = 0; i < bytes / 4; ++i) {
        uint32_t id;
        std::memcpy(&id, p + i * 4, 4);
        auto value =
            reinterpret_cast<void *(*)(void *, uint32_t, bool, void *)>(base + 0x7b8d734)(reader, id, items, ctx[1]);
        if (!action)
            reinterpret_cast<void (*)()>(base + 0x5566c5c)();
        auto fn = *reinterpret_cast<void **>(static_cast<char *>(action) + 0x18);
        auto target = *reinterpret_cast<void **>(static_cast<char *>(action) + 0x40);
        auto method = *reinterpret_cast<void **>(static_cast<char *>(action) + 0x28);
        reinterpret_cast<void (*)(void *, void *, void *, void *)>(fn)(target, value, data, method);
    }
    return bytes / 4;
}
static ProcessRead original_shared_process;
static int shared_process_objects(void *reader, uint32_t offset, void *data, void *action, bool items, void *info) {
    if (find(reader))
        buffer(reader, nullptr);
    return original_shared_process(reader, offset, data, action, items, info);
}

static void *catalogue_bytes(void *self, void *) {
    auto reader = *reinterpret_cast<void **>(static_cast<char *>(self) + 0xa0);
    if (!reader)
        reinterpret_cast<void (*)()>(base + 0x5566c5c)();
    return buffer(reader, nullptr);
}
static void catalogue_copy(void *self, void *path, void *) {
    auto bytes = catalogue_bytes(self, nullptr);
    reinterpret_cast<void (*)(void *, void *, void *)>(base + 0xab74ec0)(path, bytes, nullptr);
}
static void install_buffer_getter() {
    auto address = base + 0xb8d5cc0;
    const uint32_t expected[] = {0xf9400800, 0xd65f03c0};
    if (std::memcmp(reinterpret_cast<void *>(address), expected, 8))
        fail("catalogue buffer getter code");
    auto raw_page = sysconf(_SC_PAGESIZE);
    if (raw_page <= 0 || (raw_page & (raw_page - 1)))
        fail("catalogue getter page size");
    auto page_size = size_t(raw_page);
    auto trampoline = static_cast<uint32_t *>(mmap(reinterpret_cast<void *>(base + 0xd100000), page_size,
                                                   PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (trampoline == MAP_FAILED)
        fail("catalogue getter trampoline");
    auto delta = (intptr_t(trampoline) - intptr_t(address & ~uintptr_t(4095))) >> 12;
    if (delta < -(1 << 20) || delta >= (1 << 20))
        fail("catalogue getter branch range");
    trampoline[0] = 0x58000050;
    trampoline[1] = 0xd61f0200;
    auto target = reinterpret_cast<void *>(buffer);
    std::memcpy(trampoline + 2, &target, 8);
    __builtin___clear_cache(reinterpret_cast<char *>(trampoline), reinterpret_cast<char *>(trampoline + 4));
    if (mprotect(trampoline, page_size, PROT_READ | PROT_EXEC))
        fail("catalogue getter protection");
    uint32_t code[] = {0x90000010u | ((uint32_t(delta) & 3) << 29) | (((uint32_t(delta) >> 2) & 0x7ffff) << 5),
                       0xd61f0200};
    auto page = reinterpret_cast<void *>(address & ~(page_size - 1));
    if (mprotect(page, page_size, PROT_READ | PROT_WRITE))
        fail("catalogue getter write");
    std::memcpy(reinterpret_cast<void *>(address), code, 8);
    __builtin___clear_cache(reinterpret_cast<char *>(address), reinterpret_cast<char *>(address + 8));
    if (mprotect(page, page_size, PROT_READ | PROT_EXEC))
        fail("catalogue getter execute");
}
void install(Managed::Lookup resolve, const char *root) {
    lookup = resolve;
    if (!root || !*root)
        fail("catalogue asset root");
    asset_root = root;
    base = reinterpret_cast<uintptr_t>(resolve("il2cpp_init")) - 0x556d93c;
    {
        const uint32_t code[] = {0xd10103ff, 0xf9000bfe, 0xa90257f6, 0xa9034ff4};
        Value<0x7b8e150, bool>::install(code);
    }
    {
        const uint32_t code[] = {0xd10103ff, 0xa900fbff, 0xa90257f6, 0xa9034ff4};
        Value<0x7b8e268, Words<4>>::install(code);
    }
    {
        const uint32_t code[] = {0xd10103ff, 0xf9000bfe, 0xa90257f6, 0xa9034ff4};
        Value<0x7b8e37c, Words<1>>::install(code);
    }
    {
        const uint32_t code[] = {0xd10103ff, 0xa9017ffe, 0xa90257f6, 0xa9034ff4};
        Value<0x7b8e48c, Words<2>>::install(code);
    }
    {
        const uint32_t code[] = {0xd10103ff, 0xa9017ffe, 0xa90257f6, 0xa9034ff4};
        Value<0x7b8e778, Words<2>>::install(code);
    }
    {
        const uint32_t code[] = {0xd10103ff, 0xa9017ffe, 0xa90257f6, 0xa9034ff4};
        Value<0x7b8e884, Words<2>>::install(code);
    }
    {
        const uint32_t code[] = {0xd10103ff, 0xa9017ffe, 0xa90257f6, 0xa9034ff4};
        Value<0x7b8e990, Words<2>>::install(code);
    }
    {
        const uint32_t code[] = {0xd10103ff, 0xa9017ffe, 0xa90257f6, 0xa9034ff4};
        Value<0x7b8ea9c, Words<2>>::install(code);
    }
    {
        const uint32_t code[] = {0xd10143ff, 0xf90013fe, 0xa90357f6, 0xa9044ff4};
        Value<0x7b8eba8, Words<5>>::install(code);
    }
    {
        const uint32_t code[] = {0xd10143ff, 0xf90013fe, 0xa90357f6, 0xa9044ff4};
        Value<0x7b8ecd0, Words<8>>::install(code);
    }
    {
        const uint32_t code[] = {0xd10103ff, 0xf9000bfe, 0xa90257f6, 0xa9034ff4};
        Value<0x7b8edec, Words<3>>::install(code);
    }
    {
        const uint32_t code[] = {0xd10103ff, 0xa9017ffe, 0xa90257f6, 0xa9034ff4};
        Value<0x7b8ef08, Words<2>>::install(code);
    }
    {
        const uint32_t code[] = {0xd10143ff, 0xf90013fe, 0xa90357f6, 0xa9044ff4};
        Value<0x7b8f014, Words<7>>::install(code);
    }
    {
        const uint32_t code[] = {0xa9bb6ffe, 0xa90167fa, 0xa9025ff8, 0xa90357f6};
        original_process = reinterpret_cast<decltype(original_process)>(
            hook(base + 0x7b8d440, code, reinterpret_cast<void *>(process_objects)));
    }
    {
        const uint32_t code[] = {0xa9ba7bfd, 0xa9016ffc, 0xa90267fa, 0xa9035ff8};
        original_shared_process = reinterpret_cast<decltype(original_shared_process)>(
            hook(base + 0x7b8d528, code, reinterpret_cast<void *>(shared_process_objects)));
    }
    {
        const uint32_t code[] = {0xd101c3ff, 0xa9017bfd, 0xa9026ffc, 0xa90367fa};
        original_objects = reinterpret_cast<decltype(original_objects)>(
            hook(base + 0x7b8da04, code, reinterpret_cast<void *>(objects)));
    }
    {
        const uint32_t code[] = {0xd101c3ff, 0xa9017bfd, 0xa9026ffc, 0xa90367fa};
        original_untyped_objects = reinterpret_cast<decltype(original_untyped_objects)>(
            hook(base + 0xb8d5da8, code, reinterpret_cast<void *>(untyped_objects)));
    }
    {
        const uint32_t code[] = {0xd101c3ff, 0xa9017bfd, 0xa9026ffc, 0xa90367fa};
        original_typed_objects = reinterpret_cast<decltype(original_typed_objects)>(
            hook(base + 0xb8d6014, code, reinterpret_cast<void *>(typed_objects)));
    }
    {
        const uint32_t code[] = {0xd10203ff, 0xa9036ffe, 0xa90467fa, 0xa9055ff8};
        original_init =
            reinterpret_cast<decltype(original_init)>(hook(base + 0xb8d5a70, code, reinterpret_cast<void *>(init)));
    }
    {
        const uint32_t code[] = {0xd10183ff, 0xa90267fe, 0xa9035ff8, 0xa90457f6};
        original_array = reinterpret_cast<decltype(original_array)>(
            hook(base + 0x7b8f144, code, reinterpret_cast<void *>(read_array)));
    }
    {
        const uint32_t code[] = {0xa9bb7bfd, 0xf9000bf9, 0xa9025ff8, 0xa90357f6};
        original_shared_value = reinterpret_cast<decltype(original_shared_value)>(
            hook(base + 0x7b8e598, code, reinterpret_cast<void *>(shared_value)));
    }
    {
        const uint32_t code[] = {0xd10143ff, 0xa9025ffe, 0xa90357f6, 0xa9044ff4};
        original_string =
            reinterpret_cast<decltype(original_string)>(hook(base + 0xb8d65a4, code, reinterpret_cast<void *>(string)));
    }
    {
        const uint32_t code[] = {0xd10103ff, 0xf9000bfe, 0xa90257f6, 0xa9034ff4};
        original_string_length = reinterpret_cast<decltype(original_string_length)>(
            hook(base + 0xb8d68dc, code, reinterpret_cast<void *>(string_length)));
    }
    {
        const uint32_t code[] = {0xd10283ff, 0xa9047bfd, 0xa9056ffc, 0xa90667fa};
        ValueObjectArray<0x7b8db90>::original = reinterpret_cast<ObjectArrayRead>(
            hook(base + 0x7b8db90, code, reinterpret_cast<void *>(ValueObjectArray<0x7b8db90>::read)));
    }
    {
        const uint32_t code[] = {0xa9ba7bfd, 0xa9016ffc, 0xa90267fa, 0xa9035ff8};
        ValueObjectArray<0x7b8dd24>::original = reinterpret_cast<ObjectArrayRead>(
            hook(base + 0x7b8dd24, code, reinterpret_cast<void *>(ValueObjectArray<0x7b8dd24>::read)));
    }
    {
        const uint32_t code[] = {0xf9405008, 0xb4000068, 0xf9400900, 0xd65f03c0};
        redirect(base + 0xb4b0104, code, reinterpret_cast<void *>(catalogue_bytes));
    }
    {
        const uint32_t code[] = {0xf9405008, 0xb40000c8, 0xf9400908, 0xaa0103e0};
        redirect(base + 0xb4b0cbc, code, reinterpret_cast<void *>(catalogue_copy));
    }
    original_buffer = [](void *r, void *) { return *reinterpret_cast<void **>(static_cast<char *>(r) + 0x10); };
    install_buffer_getter();
}
} // namespace Catalogue::Stream
