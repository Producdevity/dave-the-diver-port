#pragma once
#include "types.h"
namespace NavigationUpdateWindow {
using namespace SceneObjects;
struct State {
    uintptr_t list, single;
    int index, count;
};
static std::vector<State> states;
static int (*original)(void *, void *, uint64_t, void *);
static bool busy;
static void shutdown() {
    for (const auto &s : states) {
        SceneObjects::release(s.list);
        SceneObjects::release(s.single);
    }
    states.clear();
    busy = false;
}
static int count(void *list) {
    return *static_cast<int *>(
        SceneObjects::unbox(call(method(klass(list), "get_Count", 0), list)));
}
static void *item(void *list, int index) {
    void *args[] = {&index};
    return call(method(klass(list), "get_Item", 1), list, args);
}
static void cleanup() {
    for (auto it = states.begin(); it != states.end();)
        if (!SceneObjects::target(it->list)) {
            SceneObjects::release(it->list);
            SceneObjects::release(it->single);
            it = states.erase(it);
        } else
            ++it;
}
static bool eligible(void *list, int n) {
    if (n < 2 || n > 32)
        return false;
    for (int i = 0; i < n; ++i) {
        auto value = item(list, i);
        int alignment = 0;
        if (api<int (*)(void *, int *)>("il2cpp_class_value_size")(klass(value), &alignment) != 16)
            return false;
        auto pair = static_cast<void **>(SceneObjects::unbox(value));
        if (pair[0] &&
            std::strcmp(api<const char *(*)(void *)>("il2cpp_class_get_name")(klass(pair[0])),
                        "CombinedGridGraphUpdatePromise"))
            return false;
    }
    return true;
}
static int process(void *list, void *context, uint64_t slice, void *info) {
    if (busy || !list)
        return original(list, context, slice, info);
    cleanup();
    auto it = std::find_if(states.begin(), states.end(),
                           [list](const State &s) { return SceneObjects::target(s.list) == list; });
    if (it == states.end()) {
        int n = count(list);
        if (!eligible(list, n))
            return original(list, context, slice, info);
        auto single = api<void *(*)(void *)>("il2cpp_object_new")(klass(list));
        auto held = SceneObjects::retain(single);
        call(method(klass(single), ".ctor", 0), single);
        auto weak = api<uintptr_t (*)(void *, bool)>("il2cpp_gchandle_new_weakref")(list, false);
        states.push_back({weak, held, 0, n});
        it = states.end() - 1;
        std::fprintf(stderr, "Navigation serial updates begin graphs=%d\n", n);
    }
    busy = true;
    auto single = SceneObjects::target(it->single);
    if (count(list) != it->count)
        fail("navigation update list changed");
    while (it->index < it->count) {
        int index = it->index;
        if (!count(single)) {
            auto value = item(list, index);
            auto held = SceneObjects::retain(value);
            void *args[] = {SceneObjects::unbox(value)};
            call(method(klass(single), "Add", 1), single, args);
            SceneObjects::release(held);
        }
        int pending = original(single, context, slice, info);
        auto value = item(single, 0);
        auto held = SceneObjects::retain(value);
        void *args[] = {&index, SceneObjects::unbox(value)};
        call(method(klass(list), "set_Item", 2), list, args);
        SceneObjects::release(held);
        if (pending >= 0) {
            if (pending != 0)
                fail("navigation singleton progress");
            busy = false;
            return index;
        }
        if (pending != -1)
            fail("navigation update result");
        call(method(klass(single), "Clear", 0), single);
        ++it->index;
        std::fprintf(stderr, "Navigation serial updates applied=%d/%d\n", it->index, it->count);
        if (it->index < it->count) {
            busy = false;
            return it->index;
        }
    }
    SceneObjects::release(it->list);
    SceneObjects::release(it->single);
    states.erase(it);
    busy = false;
    return -1;
}
static void install(Managed::Lookup resolve) {
    lookup = resolve;
    auto base = reinterpret_cast<uintptr_t>(resolve("il2cpp_init")) - 0x5bd45b4;
    const uint32_t words[] = { 0xa9bd5ffe, 0xa90157f6, 0xa9024ff4, 0xd0033af7 };
    original = reinterpret_cast<decltype(original)>(
        NavigationTypes::hook(base + 0x74b1f28, words, reinterpret_cast<void *>(process)));
}
} // namespace NavigationUpdateWindow
