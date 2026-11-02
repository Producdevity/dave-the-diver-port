#pragma once
#include "../managed/scene_residency.h"
#include "types.h"
#include <chrono>
#include <cmath>
extern "C" bool dave_navigation_crop(const unsigned char *, size_t, unsigned, unsigned, bool,
                                     unsigned char **, size_t *);
extern "C" void dave_navigation_free(unsigned char *, size_t);
extern "C" bool dave_navigation_crop_begin(const unsigned char *, size_t, unsigned, unsigned, bool);
extern "C" bool dave_navigation_crop_take(unsigned, unsigned, bool, unsigned char **, size_t *);
extern "C" void dave_navigation_crop_discard();
namespace NavigationResidency {
using namespace SceneObjects;
static bool restoring;
static std::vector<unsigned char> original_archive;
static thread_local bool replacing;
inline bool (*memory_checkpoint)();
inline unsigned long (*available_kib)();
static void (*original_clear)(void *, void *);
static void clear(void *self, void *info) {
    original_clear(self, info);
    if (!replacing)
        return;
    auto graphs = read(self, "graphs");
    if (graphs && length(graphs))
        fail("navigation old graphs retained");
    auto used = api<size_t (*)()>("il2cpp_gc_get_used_size");
    auto before = used();
    // Retired graphs hold 2-8 MiB; with this much headroom the next ordinary collection takes them
    // instead of a multi-second full collection at every region change.
    const auto available = available_kib ? available_kib() : 0;
    const bool collect = available < 128 * 1024;
    if (collect)
        api<void (*)(int)>("il2cpp_gc_collect")(0);
    const auto after = used();
    const bool ready = !memory_checkpoint || memory_checkpoint();
    std::fprintf(stderr,
                 "Navigation retired graphs collected=%d available_kib=%lu used_before=%zu used_after=%zu cache_ready=%d\n",
                 collect, available, before, after, ready);
}
static bool (*original_open)(void *, void *, void *);
// Cuts of the graphs currently loaded. A window that cuts at least as much is already covered by
// them, so its reload would only drop graphs the dive may still return to.
static bool applied_valid;
static int applied_bottom, applied_top;
static bool covered(int bottom, int top) { return applied_valid && bottom >= applied_bottom && top >= applied_top; }
static void (*original_deserialize)(void *, void *, void *);
// changed_id names a layer whose pending load or unload is assumed complete. With predict and a
// single resident region the window also keeps the region below it: a dive descends into it next,
// and the graphs are then already in place at that crossing instead of being rebuilt.
static bool window(int &bottom, int &top, int changed_id = 0, bool changed_loaded = false, bool predict = false) {
    if (!SceneResidency::initial_cache)
        return false;
    auto source = SceneObjects::target(SceneResidency::initial_cache);
    auto held = SceneObjects::retain(source);
    int count = *static_cast<int *>(
        SceneObjects::unbox(call(method(klass(source), "get_Count", 0), source)));
    float full_top = -INFINITY, full_bottom = INFINITY, keep_top = -INFINITY,
          keep_bottom = INFINITY;
    int retained = 0;
    std::vector<std::pair<float, float>> others;
    auto scalar = [](void *object, const char *name) {
        float result = 0;
        api<void (*)(void *, void *, void *)>("il2cpp_field_get_value")(object, field(object, name),
                                                                        &result);
        return result;
    };
    for (int i = 0; i < count; ++i) {
        void *args[] = {&i};
        auto layer = call(method(klass(source), "get_Item", 1), source, args);
        bool loaded = false, required = false;
        api<void (*)(void *, void *, void *)>("il2cpp_field_get_value")(
            layer, field(layer, "IsSceneLoaded"), &loaded);
        api<void (*)(void *, void *, void *)>("il2cpp_field_get_value")(
            layer, field(layer, "PreloadAndNotUnloadable"), &required);
        int id = 0;
        api<void (*)(void *, void *, void *)>("il2cpp_field_get_value")(layer, field(layer, "SceneID"), &id);
        if (changed_id && id == changed_id)
            loaded = changed_loaded;
        auto high = scalar(layer, "TopYCoord"), low = scalar(layer, "BottomYCoord");
        if (!std::isfinite(high) || !std::isfinite(low) || low > high)
            fail("navigation region bounds");
        full_top = std::max(full_top, high);
        full_bottom = std::min(full_bottom, low);
        if (loaded || required) {
            keep_top = std::max(keep_top, high);
            keep_bottom = std::min(keep_bottom, low);
            ++retained;
        } else {
            others.push_back({high, low});
        }
        if (!changed_id)
            std::fprintf(stderr, "Navigation region name=%s top=%g bottom=%g retained=%d\n",
                         SceneResidency::text(read(layer, "SceneName")).c_str(), high, low,
                         loaded || required);
    }
    SceneObjects::release(held);
    if (!retained || retained == count)
        return false;
    if (predict && retained == 1)
        for (auto [high, low] : others)
            if (std::fabs(high - keep_bottom) < 1.f) {
                keep_bottom = std::min(keep_bottom, low);
                break;
            }
    top = std::max(0, int(std::floor((full_top - keep_top - 10.f) / 5.f)) * 5);
    bottom = std::max(0, int(std::floor((keep_bottom - full_bottom - 10.f) / 5.f)) * 5);
    return top || bottom;
}
static bool open(void *self, void *data, void *info) {
    if (restoring) {
        applied_valid = false;
        return original_open(self, data, info);
    }
    if (!replacing) {
        auto bytes = static_cast<unsigned char *>(data) + 32;
        original_archive.assign(bytes, bytes + length(data));
    }
    int bottom = 0, top = 0;
    bool bounded = window(bottom, top, 0, false, true);
    std::fprintf(stderr, "Navigation archive bytes=%zu bounded=%d cut_bottom=%d cut_top=%d\n",
                 size_t(length(data)), bounded, bottom, top);
    // The four 0.5 m grids hold most nodes; loading them at 1 m quarters the GridNode objects.
    {
        unsigned char *bytes = nullptr;
        size_t size = 0;
        const auto started = std::chrono::steady_clock::now();
        const bool prepared = replacing && dave_navigation_crop_take(bottom, top, true, &bytes, &size);
        if (!replacing)
            dave_navigation_crop_discard();
        if (!prepared && !dave_navigation_crop(static_cast<unsigned char *>(data) + 32, length(data), bottom,
                                               top, true, &bytes, &size))
            fail("native navigation conversion");
        const auto cropped = std::chrono::steady_clock::now();
        auto replacement = api<void *(*)(void *, uintptr_t)>("il2cpp_array_new")(
            type("mscorlib", "System", "Byte"), size);
        auto held = SceneObjects::retain(replacement);
        std::memcpy(static_cast<char *>(replacement) + 32, bytes, size);
        dave_navigation_free(bytes, size);
        bool result = original_open(self, replacement, info);
        SceneObjects::release(held);
        applied_valid = result;
        applied_bottom = bottom;
        applied_top = top;
        const auto opened = std::chrono::steady_clock::now();
        std::fprintf(stderr, "Navigation native cropped original=%zu replacement=%zu opened=%d prepared=%d crop_ms=%lld open_ms=%lld\n",
                     size_t(length(data)), size, result, prepared,
                     static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(cropped - started).count()),
                     static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(opened - cropped).count()));
        return result;
    }
}
static void deserialize(void *self, void *context, void *info) {
    original_deserialize(self, context, info);
    auto b = static_cast<char *>(self);
    const int width = *reinterpret_cast<int *>(b + 88), depth = *reinterpret_cast<int *>(b + 92);
    // Each full A* grid leaves several MiB of fresh managed pages; pack them before the next graph.
    const bool packed = width * depth > 10000 && memory_checkpoint && memory_checkpoint();
    std::fprintf(stderr, "Navigation graph width=%d depth=%d node=%g center=%g,%g,%g packed=%d\n", width, depth,
                 *reinterpret_cast<float *>(b + 140), *reinterpret_cast<float *>(b + 120),
                 *reinterpret_cast<float *>(b + 124), *reinterpret_cast<float *>(b + 128), packed);
}
// The crop inflates ~10 MiB; with less headroom than this it waits for the reload instead of
// overlapping Unity's region load.
static constexpr unsigned long prepare_minimum_kib = 160UL * 1024;
static void prepare(int id, bool load) {
    if (original_archive.empty() || !available_kib)
        return;
    const auto available = available_kib();
    int bottom = 0, top = 0;
    if (available >= prepare_minimum_kib) {
        window(bottom, top, id, load);
        if (covered(bottom, top)) {
            std::fprintf(stderr, "Navigation crop covered id=%d load=%d\n", id, load);
            return;
        }
        window(bottom, top, id, load, true);
    }
    const bool started = available >= prepare_minimum_kib &&
                         dave_navigation_crop_begin(original_archive.data(), original_archive.size(), bottom, top, true);
    std::fprintf(stderr, "Navigation crop prepared=%d id=%d load=%d cut_bottom=%d cut_top=%d available_kib=%lu\n",
                 started, id, load, bottom, top, available);
}
static void restore(bool full = true) {
    if (!original_open || restoring)
        fail("navigation restore scope");
    if (!full && applied_valid) {
        int bottom = 0, top = 0;
        window(bottom, top);
        if (covered(bottom, top)) {
            dave_navigation_crop_discard();
            std::fprintf(stderr, "Navigation reload skipped covered cut_bottom=%d/%d cut_top=%d/%d\n", bottom, applied_bottom,
                         top, applied_top);
            return;
        }
    }
    void *data = nullptr;
    uintptr_t held = 0;
    {
        if (original_archive.empty())
            fail("navigation original archive missing");
        data = api<void *(*)(void *, uintptr_t)>("il2cpp_array_new")(
            type("mscorlib", "System", "Byte"), original_archive.size());
        held = SceneObjects::retain(data);
        std::memcpy(static_cast<char *>(data) + 32, original_archive.data(),
                    original_archive.size());
    }
    auto path_type = type("AstarPathfindingProject", "", "AstarPath");
    auto active_field = api<void *(*)(void *, const char *)>("il2cpp_class_get_field_from_name")(
        path_type, "active");
    void *active = nullptr;
    api<void (*)(void *, void *)>("il2cpp_field_static_get_value")(active_field, &active);
    if (!active)
        fail("navigation active path");
    auto astar_data = read(active, "data");
    void *args[] = {data};
    restoring = full;
    replacing = true;
    call(signature(klass(astar_data), "DeserializeGraphs", {"Byte[]"}), astar_data, args);
    replacing = false;
    restoring = false;
    SceneObjects::release(held);
    std::fprintf(stderr, "Navigation original archive reloaded\n");
}
static void install(Managed::Lookup resolve) {
    lookup = resolve;
    auto base = reinterpret_cast<uintptr_t>(resolve("il2cpp_init")) - 0x5bd45b4;
    const uint32_t open_words[] = { 0xf81d0ffe, 0xa90157f6, 0xa9024ff4, 0x90033cf4 };
    original_open = reinterpret_cast<decltype(original_open)>(
        NavigationTypes::hook(base + 0x7473170, open_words, reinterpret_cast<void *>(open)));
    const uint32_t deserialize_words[] = {0xa9bc67fe, 0xa9015ff8, 0xa90257f6, 0xa9034ff4};
    original_deserialize = reinterpret_cast<decltype(original_deserialize)>(NavigationTypes::hook(
        base + 0x74c82bc, deserialize_words, reinterpret_cast<void *>(deserialize)));
    {
        const uint32_t clear_words[] = {0xd100c3ff, 0xa9024ffe, 0x2a1f03e1, 0xaa0003f3};
        original_clear = reinterpret_cast<decltype(original_clear)>(
            NavigationTypes::hook(base + 0x7451f34, clear_words, reinterpret_cast<void *>(clear)));
    }
}
} // namespace NavigationResidency
