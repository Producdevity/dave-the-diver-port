#pragma once
#include "scalar_updates.h"
extern "C" bool dave_buffer_pack(const unsigned char *, size_t, unsigned char **, size_t *);
extern "C" bool dave_buffer_unpack(const unsigned char *, size_t, unsigned char *, size_t);
extern "C" void dave_buffer_free(unsigned char *, size_t);
namespace NavigationNativeData {
using namespace SceneObjects;
struct Point {
    float x, y, z;
};
struct Rotation {
    float x, y, z, w;
};
struct Array {
    unsigned char *data;
    int length, allocator;
};
static_assert(sizeof(Array) == 16);
static constexpr unsigned offsets[] = {32, 48, 64, 80, 112, 128};
static constexpr unsigned strides[] = {12, 8, 4, 4, 1, 1};
struct Stored {
    uintptr_t graph;
    std::vector<unsigned char> bytes[6];
    size_t lengths[6];
};
struct Pending {
    uintptr_t promise, graph;
};
static bool enabled;
static std::vector<Stored> stored;
static std::vector<Pending> pending;
static void (*original_load)(void *, void *, bool, void *);
static void *(*original_update)(void *, void *, void *);
static void (*original_apply)(void *, void *, void *);
static void (*original_dispose)(void *, void *);
static void (*original_recalculate)(void *, uint64_t, uint64_t, void *);
static void (*original_serialize)(void *, void *, void *);
static void *(*original_snapshot)(void *, void *, void *);
static void (*original_relocate)(void *, Point, Rotation, float, float, float, void *);
static void (*allocate)(void *, void *, void *);
static void (*dispose_data)(void *, void *);
static uintptr_t weak(void *object) {
    return api<uintptr_t (*)(void *, bool)>("il2cpp_gchandle_new_weakref")(object, false);
}
static unsigned char *data(void *graph) { return static_cast<unsigned char *>(graph) + 272; }
static void cleanup() {
    for (auto it = stored.begin(); it != stored.end();)
        if (!SceneObjects::target(it->graph)) {
            SceneObjects::release(it->graph);
            it = stored.erase(it);
        } else
            ++it;
    for (auto it = pending.begin(); it != pending.end();)
        if (!SceneObjects::target(it->graph) || !SceneObjects::target(it->promise)) {
            SceneObjects::release(it->graph);
            SceneObjects::release(it->promise);
            it = pending.erase(it);
        } else
            ++it;
}
static void compact(void *graph, const char *reason) {
    if (!enabled)
        return;
    cleanup();
    for (auto &s : stored)
        if (SceneObjects::target(s.graph) == graph)
            return;
    auto current = data(graph);
    Stored candidate{};
    size_t raw = 0, packed = 0;
    for (unsigned i = 0; i < 6; ++i) {
        auto ar = *reinterpret_cast<Array *>(current + offsets[i]);
        if (!ar.data || ar.length <= 0 || ar.length > 1000000 || ar.allocator != 4)
            return;
        auto count = size_t(ar.length) * strides[i];
        candidate.lengths[i] = count;
        unsigned char *output = nullptr;
        size_t size = 0;
        if (!dave_buffer_pack(ar.data, count, &output, &size))
            fail("navigation buffer compression");
        candidate.bytes[i].assign(output, output + size);
        dave_buffer_free(output, size);
        std::vector<unsigned char> check(count);
        if (!dave_buffer_unpack(candidate.bytes[i].data(), size, check.data(), count) ||
            std::memcmp(check.data(), ar.data, count))
            fail("navigation buffer byte parity");
        raw += count;
        packed += size;
    }
    if (packed >= raw)
        return;
    candidate.graph = weak(graph);
    stored.push_back(std::move(candidate));
    alignas(16) unsigned char detached[152];
    std::memcpy(detached, current, sizeof detached);
    std::memset(detached + 96, 0, 16);
    for (auto offset : offsets)
        std::memset(current + offset, 0, 16);
    dispose_data(detached, nullptr);
    std::fprintf(
        stderr,
        "Navigation native buffers compressed graph=%p raw=%zu packed=%zu saved=%zu reason=%s\n",
        graph, raw, packed, raw - packed, reason);
}
static void ensure(void *graph, const char *reason) {
    cleanup();
    auto it = std::find_if(stored.begin(), stored.end(), [graph](const Stored &s) {
        return SceneObjects::target(s.graph) == graph;
    });
    if (it == stored.end())
        return;
    auto current = data(graph);
    alignas(16) unsigned char rebuilt[152];
    std::memcpy(rebuilt, current, sizeof rebuilt);
    std::memset(rebuilt + 32, 0, 112);
    allocate(rebuilt, nullptr, nullptr);
    alignas(16) unsigned char normals[152]{};
    std::memcpy(normals + 96, rebuilt + 96, 16);
    dispose_data(normals, nullptr);
    for (unsigned i = 0; i < 6; ++i) {
        auto ar = *reinterpret_cast<Array *>(rebuilt + offsets[i]);
        if (!ar.data || size_t(ar.length) * strides[i] != it->lengths[i] ||
            !dave_buffer_unpack(it->bytes[i].data(), it->bytes[i].size(), ar.data, it->lengths[i]))
            fail("navigation buffer restoration");
        std::memcpy(current + offsets[i], &ar, sizeof ar);
    }
    SceneObjects::release(it->graph);
    stored.erase(it);
    std::fprintf(stderr, "Navigation native buffers restored graph=%p reason=%s\n", graph, reason);
}
static void load(void *self, void *context, bool normals, void *info) {
    original_load(self, context, normals, info);
    compact(self, "deserialize");
}
static void *update(void *self, void *updates, void *info) {
    bool scalar = NavigationScalarUpdate::eligible(self, updates);
    if (!scalar)
        ensure(self, "graph update");
    auto result = original_update(self, updates, info);
    if (scalar)
        NavigationScalarUpdate::schedule(result, self, updates);
    if (result)
        pending.push_back({weak(result), weak(self)});
    return result;
}
static void apply(void *self, void *context, void *info) {
    void *graph = nullptr;
    for (auto it = pending.begin(); it != pending.end(); ++it)
        if (SceneObjects::target(it->promise) == self) {
            graph = SceneObjects::target(it->graph);
            SceneObjects::release(it->promise);
            SceneObjects::release(it->graph);
            pending.erase(it);
            break;
        }
    auto held = graph ? SceneObjects::retain(graph) : 0;
    if (graph && NavigationScalarUpdate::apply(self, context)) {
        for (auto it = stored.begin(); it != stored.end();)
            if (SceneObjects::target(it->graph) == graph) {
                SceneObjects::release(it->graph);
                it = stored.erase(it);
            } else
                ++it;
        auto current = data(graph);
        auto normals = *reinterpret_cast<Array *>(current + 96);
        alignas(16) unsigned char detached[152];
        std::memcpy(detached, current, 152);
        std::memset(detached + 96, 0, 16);
        dispose_data(detached, nullptr);
        std::memset(current + 32, 0, 112);
        original_load(graph, nullptr, false, nullptr);
        alignas(16) unsigned char fresh[152]{};
        std::memcpy(fresh + 96, current + 96, 16);
        dispose_data(fresh, nullptr);
        std::memcpy(current + 96, &normals, 16);
    }
    original_apply(self, context, info);
    if (graph)
        compact(graph, "update complete");
    if (held)
        SceneObjects::release(held);
}
static void dispose(void *self, void *info) {
    NavigationScalarUpdate::cancel(self);
    for (auto it = pending.begin(); it != pending.end();)
        if (SceneObjects::target(it->graph) == self) {
            SceneObjects::release(it->promise);
            SceneObjects::release(it->graph);
            it = pending.erase(it);
        } else
            ++it;
    for (auto it = stored.begin(); it != stored.end();)
        if (SceneObjects::target(it->graph) == self) {
            SceneObjects::release(it->graph);
            it = stored.erase(it);
        } else
            ++it;
    original_dispose(self, info);
}
static void shutdown() {
    NavigationScalarUpdate::cancel();
    for (const auto &s : pending) {
        SceneObjects::release(s.promise);
        SceneObjects::release(s.graph);
    }
    for (const auto &s : stored)
        SceneObjects::release(s.graph);
    pending.clear();
    stored.clear();
}
static void recalculate(void *self, uint64_t low, uint64_t high, void *info) {
    ensure(self, "connections");
    original_recalculate(self, low, high, info);
}
static void serialize(void *self, void *context, void *info) {
    ensure(self, "serialization");
    original_serialize(self, context, info);
}
static void *snapshot(void *self, void *bounds, void *info) {
    ensure(self, "snapshot");
    return original_snapshot(self, bounds, info);
}
static void relocate(void *self, Point point, Rotation rotation, float size, float aspect,
                     float angle, void *info) {
    ensure(self, "relocation");
    original_relocate(self, point, rotation, size, aspect, angle, info);
}
static void install(Managed::Lookup resolve) {
    enabled = true;
    lookup = resolve;
    auto base = reinterpret_cast<uintptr_t>(resolve("il2cpp_init")) - 0x5bd45b4;
    allocate = reinterpret_cast<decltype(allocate)>(base + 0x7466534);
    dispose_data = reinterpret_cast<decltype(dispose_data)>(base + 0x7466b18);
    const uint32_t load_words[] = {0xd10683ff, 0xa9157bfd, 0xa91667fa, 0xa9175ff8};
    original_load = reinterpret_cast<decltype(original_load)>(
        NavigationTypes::hook(base + 0x74c84b4, load_words, reinterpret_cast<void *>(load)));
    const uint32_t update_words[] = { 0xa9bd5ffe, 0xa90157f6, 0xa9024ff4, 0xd0033a55 };
    original_update = reinterpret_cast<decltype(original_update)>(
        NavigationTypes::hook(base + 0x74c5eac, update_words, reinterpret_cast<void *>(update)));
    const uint32_t apply_words[] = {0xf81b0ffe, 0xa90167fa, 0xa9025ff8, 0xa90357f6};
    original_apply = reinterpret_cast<decltype(original_apply)>(
        NavigationTypes::hook(base + 0x74cd6dc, apply_words, reinterpret_cast<void *>(apply)));
    const uint32_t dispose_words[] = { 0xa9be57fe, 0xa9014ff4, 0x90033a95, 0x9002f274 };
    original_dispose = reinterpret_cast<decltype(original_dispose)>(
        NavigationTypes::hook(base + 0x74bf848, dispose_words, reinterpret_cast<void *>(dispose)));
    const uint32_t recalculate_words[] = {0xfc190fe8, 0xa9017bfd, 0xa9026ffc, 0xa90367fa};
    original_recalculate = reinterpret_cast<decltype(original_recalculate)>(NavigationTypes::hook(
        base + 0x74c3a94, recalculate_words, reinterpret_cast<void *>(recalculate)));
    const uint32_t serialize_words[] = {0x6dbb23e9, 0xa90167fe, 0xa9025ff8, 0xa90357f6};
    original_serialize = reinterpret_cast<decltype(original_serialize)>(NavigationTypes::hook(
        base + 0x74c8180, serialize_words, reinterpret_cast<void *>(serialize)));
    const uint32_t snapshot_words[] = {0xf81c0ffd, 0xa9015ffe, 0xa90257f6, 0xa9034ff4};
    original_snapshot = reinterpret_cast<decltype(original_snapshot)>(NavigationTypes::hook(
        base + 0x74c5fcc, snapshot_words, reinterpret_cast<void *>(snapshot)));
    const uint32_t relocate_words[] = {0x6db83bef, 0x6d0133ed, 0x6d022beb, 0x6d0323e9};
    original_relocate = reinterpret_cast<decltype(original_relocate)>(NavigationTypes::hook(
        base + 0x74bfeb8, relocate_words, reinterpret_cast<void *>(relocate)));
}
} // namespace NavigationNativeData
