#pragma once
#include "fish_residency.h"
#include "fish_spawn_assets.h"
#include "fish_spawn_gate.h"
#include <array>
namespace FishAsyncSpawn {
using namespace SceneObjects;
static bool installed, layout_checked;
struct Backend {
    using Spec = FishResidency::Spec;
    static bool changing_scene() { return FishResidency::changing_scene(); }
    static unsigned long available_memory() { return FishResidency::available_memory(); }
    static bool valid(void *owner) {
        return FishResidency::alive(owner) &&
               FishResidency::states.find(owner) != FishResidency::states.end();
    }
    static uintptr_t retain_owner(void *owner) {
        return api<uintptr_t (*)(void *, bool)>("il2cpp_gchandle_new_weakref")(owner, false);
    }
    static void *owner_target(uintptr_t owner) { return SceneObjects::target(owner); }
    static void release_owner(uintptr_t &owner) { FishResidency::release_root(owner); }
    static bool asset_ready(uintptr_t lease) { return AssetLeases::ready(lease); }
    static void release_asset(uintptr_t &lease) { AssetLeases::release(lease); }
    [[noreturn]] static void fail(const char *message) { Managed::fail(message); }
    static const Spec *select(void *self, void *iterator) {
        auto state = FishResidency::bind(self);
        if (!state)
            return nullptr;
        if (!layout_checked) {
            for (auto entry : std::array<std::pair<const char *, size_t>, 3>{
                     {{"<>1__state", 16}, {"<>2__current", 24}, {"<>4__this", 32}}})
                if (api<size_t (*)(void *)>("il2cpp_field_get_offset")(field(iterator, entry.first)) !=
                    entry.second)
                    fail("fish coroutine layout");
            layout_checked = true;
        }
        if (read(iterator, "<>4__this") != self)
            fail("fish coroutine owner");
        const int kind = *reinterpret_cast<int *>(static_cast<char *>(self) + 32);
        if (kind != 0 && kind != 1)
            return nullptr;
        const FishResidency::Spec *spec = nullptr;
        void *owner = self;
        if (kind == 1) {
            const int selected_kind = FishResidency::randomKind(self);
            auto values = FishResidency::list(self, selected_kind);
            int count = values ? *reinterpret_cast<int *>(static_cast<char *>(values) + 24) : 0;
            if (count) {
                if (!state->prepared_selection) {
                    auto choice = FishResidency::original_random(self, nullptr);
                    if (!choice)
                        fail("async original fish choice");
                    state->prepared_selection = SceneObjects::retain(choice);
                    for (auto entry : state->specs)
                        if (entry->kind == selected_kind &&
                            FishResidency::selector(self, entry->kind, entry->index) == choice) {
                            state->prepared_spec = entry;
                            break;
                        }
                }
                owner = SceneObjects::target(state->prepared_selection);
                if (!owner)
                    fail("async retained fish choice");
                spec = state->prepared_spec;
            } else
                for (auto entry : state->specs)
                    if (!entry->kind) {
                        spec = entry;
                        break;
                    }
        } else
            for (auto entry : state->specs)
                if (!entry->kind) {
                    spec = entry;
                    break;
                }
        if (!spec || read(owner, spec->kind ? "data" : "FishPrefabOrGroup"))
            return nullptr;
        if (auto at = state->templates.find(spec);
            at != state->templates.end() && FishResidency::alive(SceneObjects::target(at->second)))
            return nullptr;
        return spec;
    }
    static uintptr_t begin_asset(const Spec &spec) {
        if (FishResidency::prefetch.lease)
            fail("legacy fish prefetch overlap");
        auto lease = AssetLeases::begin(spec.asset.c_str());
        return lease;
    }
    static void complete(void *owner, const Spec &spec, uintptr_t &lease) {
        if (FishResidency::prefetch.lease)
            fail("async fish lease overlap");
        FishResidency::prefetch = {owner, &spec, lease};
        lease = 0;
        FishResidency::ensure(owner, FishResidency::states.at(owner), spec, "coroutine-ready");
        if (FishResidency::prefetch.lease) {
            AssetLeases::release(FishResidency::prefetch.lease);
            FishResidency::prefetch = {};
        }
    }
};
static FishSpawnAssets::Queue<Backend> queue;
static unsigned choices() {
    unsigned n = 0;
    for (auto &entry : FishResidency::states)
        n += entry.second.prepared_selection != 0;
    return n;
}
static unsigned ready(void *self, void *iterator) { return queue.ready(self, iterator); }
static void poll(unsigned frame) { queue.poll(frame); }
static void shutdown() { queue.cancel(); }
static void configure(bool active) {
    if (!installed || FishResidency::asynchronous_prefetch)
        fail("async fish configuration");
    if (!queue.configure(active)) {
        std::fprintf(stderr, "Fish coroutine async change rejected pending=1\n");
        return;
    }
    const auto &s = queue.stats;
    std::fprintf(stderr,
                 "Fish coroutine async enabled=%d max_pending=1 min_available_kib=98304 starts=%u "
                 "completed=%u yields=%u cancelled=%u fallbacks=%u\n",
                 queue.active(), s.starts, s.completed, s.yields, s.cancelled, s.fallbacks);
}
static void report() {
    const auto &s = queue.stats;
    std::fprintf(stderr,
                 "Fish coroutine async state enabled=%d pending=%d choices=%u starts=%u completed=%u "
                 "yields=%u cancelled=%u fallbacks=%u\n",
                 queue.active(), queue.busy(), choices(), s.starts, s.completed, s.yields, s.cancelled,
                 s.fallbacks);
}
static void install(Managed::Lookup lookup) {
    if (!FishResidency::enabled)
        return;
    if (FishResidency::asynchronous_prefetch)
        fail("async fish prefetch conflict");
    const auto base = reinterpret_cast<uintptr_t>(lookup("il2cpp_init")) - 0x5bd45b4;
    if (!dave_install_fish_spawn_gate(base))
        fail("fish coroutine code version");
    installed = true;
    configure(true);
}
} // namespace FishAsyncSpawn
extern "C" unsigned dave_fish_spawn_ready(void *self, void *iterator) {
    return FishAsyncSpawn::ready(self, iterator);
}
