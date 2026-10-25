#pragma once
#include <cstdint>

namespace FishSpawnAssets {
template <class Backend> class Queue {
    using Spec = typename Backend::Spec;
    struct Pending {
        void* identity{};
        uintptr_t owner{}, lease{};
        const Spec* spec{};
    } pending;
    bool enabled = true;
    bool admission_used{};
    unsigned admission_frame = ~0u;

    void clear() {
        if (pending.lease)
            Backend::release_asset(pending.lease);
        if (pending.owner)
            Backend::release_owner(pending.owner);
        pending = {};
    }

    void drain() {
        if (!pending.owner)
            return;
        auto owner = Backend::owner_target(pending.owner);
        if (owner != pending.identity || !Backend::valid(owner)) {
            cancel();
            return;
        }
        if (!Backend::asset_ready(pending.lease))
            return;
        Backend::complete(owner, *pending.spec, pending.lease);
        admission_used = true;
        ++stats.completed;
        clear();
    }

public:
    struct Statistics {
        unsigned starts{}, yields{}, completed{}, cancelled{};
    } stats;

    Queue() = default;
    Queue(const Queue&) = delete;
    Queue& operator=(const Queue&) = delete;

    bool active() const { return enabled; }
    bool busy() const { return pending.owner != 0; }

    bool configure(bool active) {
        if (busy())
            return false;
        enabled = active;
        return true;
    }

    void cancel() {
        if (busy())
            ++stats.cancelled;
        clear();
    }

    unsigned ready(void* allocator, void* iterator) {
        if (!enabled)
            return 1;
        if (Backend::changing_scene()) {
            cancel();
            return 1;
        }
        drain();
        if (busy()) {
            ++stats.yields;
            return 0;
        }
        auto spec = Backend::select(allocator, iterator);
        if (!spec)
            return 1;
        if (admission_used) {
            ++stats.yields;
            return 0;
        }
        pending.identity = allocator;
        pending.spec = spec;
        pending.owner = Backend::retain_owner(allocator);
        if (!pending.owner)
            Backend::fail("fish allocator root");
        pending.lease = Backend::begin_asset(*spec);
        if (!pending.lease)
            Backend::fail("fish asset operation");
        admission_used = true;
        ++stats.starts;
        ++stats.yields;
        return 0;
    }

    void poll(unsigned frame) {
        if (frame != admission_frame) {
            admission_frame = frame;
            admission_used = false;
        }
        if (!busy())
            return;
        if (Backend::changing_scene())
            cancel();
        else
            drain();
    }
};
} // namespace FishSpawnAssets
