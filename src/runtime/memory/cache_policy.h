#pragma once
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace MemoryCache {
struct Scene {
    bool known = false;
    bool changing = false;
    bool startup_ready = false;
    bool collector_disabled = false;
    unsigned generation = 0;
};

struct LoadingWindow {
    bool observed = false, changed = false;
    unsigned generation = 0, last_frame = 0, last_change = 0;
    void observe(bool changing, unsigned current, unsigned frame) {
        if (frame < last_frame)
            observed = changed = false;
        if (changing || (observed && generation != current)) {
            changed = true;
            last_change = frame;
        }
        observed = true;
        generation = current;
        last_frame = frame;
    }
    bool active(unsigned frame) const { return changed && frame >= last_change && frame - last_change < 30; }
};

class RecoveryScan {
    size_t pages = 0, empty_scanned = 0;

  public:
    bool poll(size_t total, size_t scanned, bool reclaimed) {
        if (pages != total || reclaimed) {
            pages = total;
            empty_scanned = 0;
        }
        if (reclaimed)
            return true;
        if (scanned >= pages - empty_scanned) {
            empty_scanned = 0;
            return false;
        }
        empty_scanned += scanned;
        return true;
    }
};

inline bool loading_checkpoint(bool changing, bool recently_loading, unsigned long available) {
    return changing || (recently_loading && available < 96UL * 1024);
}

// Loads run reclamation before allocation-heavy steps. A full metadata repack stops the world for
// 0.5-1 s, so loads repack only once a region load (40-70 MiB) could reach the 64 MiB guard.
struct LoadingReclaim {
    bool grow, repack;
};
inline LoadingReclaim loading_reclaim(unsigned long available) {
    return {available < 144UL * 1024, available < 136UL * 1024};
}

inline size_t metadata_target(unsigned long available, bool recovering) {
    if (available < 96UL * 1024)
        return 72UL * 1024 * 1024;
    if (available < 128UL * 1024)
        return 64UL * 1024 * 1024;
    return (recovering ? 56UL : 48UL) * 1024 * 1024;
}

template <class Backend> class Coordinator {
    Backend& backend;
    LoadingWindow window;
    bool initialized = false, packing_allowed = false, recovering = false;
    unsigned observed_generation = 0, completed_generation = 0, stable_since = 0;
    std::chrono::steady_clock::time_point last_growth{}, last_metadata{}, next_metadata{};

  public:
    explicit Coordinator(Backend& value) : backend(value) {}
    bool loading(unsigned frame) const { return window.active(frame); }
    void poll(unsigned frame, const Scene& scene, unsigned long available, std::chrono::steady_clock::time_point now) {
        if (frame < 30)
            return;
        if (frame % 6 == 0) {
            packing_allowed = false;
            if (scene.known && backend.metadata_active()) {
                window.observe(scene.changing, scene.generation, frame);
                if (scene.changing || observed_generation != scene.generation) {
                    observed_generation = scene.generation;
                    stable_since = frame;
                }
                if (!scene.collector_disabled) {
                    if (backend.managed_active() && (scene.changing || window.active(frame)) &&
                        available < 144UL * 1024 &&
                        (available < 112UL * 1024 || now - last_growth >= std::chrono::milliseconds(500))) {
                        backend.grow_managed();
                        last_growth = now;
                    }
                    packing_allowed = !scene.changing;
                    if (!scene.changing && frame - stable_since >= 30) {
                        if (!backend.managed_active()) {
                            backend.install_managed();
                            initialized = true;
                            completed_generation = scene.generation;
                        } else if (!initialized || completed_generation != scene.generation) {
                            backend.repack_managed();
                            initialized = true;
                            completed_generation = scene.generation;
                        }
                    }
                }
            }
        }
        if (packing_allowed && scene.known && !scene.changing && !scene.collector_disabled)
            backend.repack_collector();
        if (frame % 6 && !recovering)
            return;
        if (!backend.metadata_active()) {
            if (frame % 30 == 0 && scene.known && scene.startup_ready && !scene.changing && !scene.collector_disabled)
                backend.install_metadata();
            return;
        }
        if (scene.collector_disabled)
            return;
        if (available >= (recovering ? 224UL : 192UL) * 1024 ||
            backend.metadata_saving() >= metadata_target(available, recovering)) {
            recovering = false;
            return;
        }
        const bool changing = !scene.known || scene.changing || window.active(frame);
        if (!changing && available >= 96UL * 1024 && frame % 6)
            return;
        if (changing) {
            recovering = false;
            if (!loading_reclaim(available).repack ||
                (available >= 96UL * 1024 && now - last_metadata < std::chrono::seconds(2)))
                return;
            last_metadata = now;
            next_metadata = {};
            backend.repack_metadata();
        } else {
            recovering = true;
            if (now < next_metadata)
                return;
            if (!backend.step_metadata(128, 3000000))
                next_metadata = now + std::chrono::milliseconds(250);
        }
    }
};
} // namespace MemoryCache
