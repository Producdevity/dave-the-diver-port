#pragma once
#include "../managed/method_lookup_cache.h"
#include "method_items.h"
namespace MetadataLookup {
using Method = MetadataItems::Method;
static Method* (*original)(void*, const char*, int, uint32_t, void**);
// IL2CPP method records remain valid until this process tears down its domain.
static MethodLookupCache::Table<4096> cache;
static Method* lookup(void* klass, const char* name, int arguments, uint32_t flags, void** types) {
    using namespace MetadataItems;
    fn<void (*)(void*)>(0x5c2f05c)(klass);
    Lock lock;
    if (auto value = cache.find(klass, name, arguments, flags, types))
        return static_cast<Method*>(value);
    for (auto current = klass; current; current = field<void*>(current, 0x58)) {
        if (field<uint8_t>(current, 0x132)) {
            auto result = original(current, name, arguments, flags, types);
            cache.store(klass, name, arguments, flags, result, types);
            return result;
        }
        auto generic = field<void*>(current, 0x60);
        auto definition = generic ? fn<void* (*)(void*)>(0x5c24d90)(generic) : current;
        auto n = field<uint16_t>(definition, 0x120);
        for (uint32_t i = 0; i < n; ++i) {
            auto d = fn<MethodData (*)(void*, uint32_t)>(0x5c1caf8)(definition, i);
            if ((arguments != -1 && d.parameters != arguments) || (flags & ~d.flags) || std::strcmp(name, d.name))
                continue;
            auto method = get(first(definition) + i);
            if (generic)
                method = fn<Method* (*)(Method*, void*)>(0x5be84fc)(method, static_cast<char*>(generic) + 8);
            bool match = true;
            if (arguments > 0 && types)
                for (int p = 0; p < arguments; ++p) {
                    if (!fn<bool (*)(void*, void*)>(0x5bec948)(method->parameters[p], types[p])) {
                        match = false;
                        break;
                    }
                }
            if (match) {
                cache.store(klass, name, arguments, flags, method, types);
                return method;
            }
        }
    }
    return nullptr;
}
static void install(uintptr_t base) {
    const uint32_t code[] = {0xd10183ff, 0xa9016ffe, 0xa90267fa, 0xa9035ff8};
    original = reinterpret_cast<decltype(original)>(
        MetadataItems::hook(base + 0x5c2f568, code, reinterpret_cast<void*>(lookup)));
}
} // namespace MetadataLookup
