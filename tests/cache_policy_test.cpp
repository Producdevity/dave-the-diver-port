#include "../src/runtime/memory/cache_policy.h"
#include <cassert>
#include <cstdio>

struct Backend {
    bool metadata = false, managed = false, progress = true, track_scan = false;
    MemoryCache::RecoveryScan scan;
    size_t saving = 0;
    unsigned installs = 0, growth = 0, repacks = 0, collector = 0, full = 0, batches = 0;
    bool metadata_active() const { return metadata; }
    bool managed_active() const { return managed; }
    size_t metadata_saving() const { return saving; }
    void install_metadata() { metadata = true; }
    void install_managed() {
        managed = true;
        ++installs;
    }
    void grow_managed() { ++growth; }
    void repack_managed() { ++repacks; }
    void repack_collector() { ++collector; }
    void repack_metadata() { ++full; }
    bool step_metadata(size_t pages, uint64_t nanoseconds) {
        assert(pages == 128 && nanoseconds == 3000000);
        ++batches;
        return track_scan ? scan.poll(1000, 100, false) : progress;
    }
};
using Clock = std::chrono::steady_clock;
static auto time(unsigned milliseconds) { return Clock::time_point(std::chrono::milliseconds(milliseconds)); }

static void startup_and_collector_ordering() {
    Backend backend;
    MemoryCache::Coordinator<Backend> policy(backend);
    MemoryCache::Scene scene{true, false, true, true, 1};
    policy.poll(570, scene, 256 * 1024, time(20000));
    assert(!backend.metadata && !backend.managed);
    scene.collector_disabled = true;
    policy.poll(600, scene, 256 * 1024, time(20000));
    assert(!backend.metadata);
    scene.collector_disabled = false;
    scene.changing = true;
    policy.poll(630, scene, 256 * 1024, time(20000));
    assert(!backend.metadata);
    scene.changing = false;
    scene.startup_ready = false;
    policy.poll(660, scene, 256 * 1024, time(20000));
    assert(!backend.metadata);
    scene.startup_ready = true;
    policy.poll(690, scene, 256 * 1024, time(20000));
    assert(backend.metadata && !backend.managed);
    policy.poll(696, scene, 256 * 1024, time(20200));
    assert(!backend.managed);
    policy.poll(720, scene, 256 * 1024, time(20600));
    assert(!backend.managed);
    policy.poll(726, scene, 256 * 1024, time(20800));
    assert(backend.installs == 1);
    const auto collector = backend.collector;
    scene.collector_disabled = true;
    scene.generation = 2;
    policy.poll(732, scene, 64 * 1024, time(21000));
    assert(backend.full == 0 && backend.growth == 0 && backend.collector == collector);
    scene.collector_disabled = false;
    policy.poll(756, scene, 256 * 1024, time(22000));
    assert(backend.repacks == 0);
    policy.poll(762, scene, 256 * 1024, time(22200));
    assert(backend.installs == 1 && backend.repacks == 1);
}

static void loading_tail_and_growth_cadence() {
    Backend backend;
    backend.metadata = backend.managed = true;
    MemoryCache::Coordinator<Backend> policy(backend);
    MemoryCache::Scene scene{true, true, false, false, 1};
    policy.poll(600, scene, 128 * 1024, time(20000));
    assert(backend.growth == 1 && backend.full == 1 && backend.batches == 0);
    scene.changing = false;
    policy.poll(606, scene, 128 * 1024, time(20200));
    assert(policy.loading(606) && backend.growth == 1 && backend.full == 1);
    policy.poll(612, scene, 128 * 1024, time(20600));
    assert(backend.growth == 2);
    policy.poll(618, scene, 100 * 1024, time(20700));
    assert(backend.growth == 3);
    policy.poll(630, scene, 128 * 1024, time(23000));
    assert(!policy.loading(630) && backend.batches == 1 && backend.repacks == 1);
    assert(backend.growth == 3);
}

static void pressure_preserves_headroom_and_bounds_work() {
    Backend backend;
    backend.metadata = backend.managed = true;
    backend.saving = 48 * 1024 * 1024;
    MemoryCache::Coordinator<Backend> policy(backend);
    MemoryCache::Scene scene{true, false, false, false, 0};
    policy.poll(600, scene, 160 * 1024, time(20000));
    assert(backend.batches == 0);
    backend.saving = 0;
    policy.poll(606, scene, 160 * 1024, time(20200));
    assert(backend.batches == 1);
    policy.poll(612, scene, 200 * 1024, time(20400));
    assert(backend.batches == 2);
    policy.poll(618, scene, 224 * 1024, time(20600));
    assert(backend.batches == 2);
    policy.poll(624, scene, 200 * 1024, time(20800));
    assert(backend.batches == 2);
    scene.known = false;
    policy.poll(630, scene, 128 * 1024, time(23000));
    assert(backend.full == 1 && backend.batches == 2);
    assert(MemoryCache::metadata_target(95 * 1024, false) == 72 * 1024 * 1024);
    assert(MemoryCache::metadata_target(96 * 1024, false) == 64 * 1024 * 1024);
    assert(MemoryCache::metadata_target(128 * 1024, true) == 56 * 1024 * 1024);
}

static void exhausted_recovery_backoff() {
    Backend backend;
    backend.metadata = backend.managed = true;
    backend.progress = false;
    MemoryCache::Coordinator<Backend> policy(backend);
    MemoryCache::Scene scene{true, false, false, false, 0};
    policy.poll(600, scene, 64 * 1024, time(20000));
    assert(backend.batches == 1);
    for (unsigned frame = 601; frame < 630; ++frame)
        policy.poll(frame, scene, 64 * 1024, time(20000 + frame - 600));
    assert(backend.batches == 1);
    policy.poll(630, scene, 64 * 1024, time(20250));
    assert(backend.batches == 2);
    scene.changing = true;
    policy.poll(636, scene, 64 * 1024, time(20260));
    assert(backend.full == 1);
    scene.changing = false;
    backend.progress = true;
    policy.poll(666, scene, 64 * 1024, time(20300));
    assert(backend.batches == 3);
    policy.poll(667, scene, 64 * 1024, time(20301));
    assert(backend.batches == 4);
}

static void early_startup_and_immediate_continue() {
    Backend backend;
    MemoryCache::Coordinator<Backend> policy(backend);
    MemoryCache::Scene scene{true, false, true, false, 1};
    policy.poll(24, scene, 256 * 1024, time(1000));
    assert(!backend.metadata && !backend.managed);
    policy.poll(30, scene, 256 * 1024, time(1100));
    assert(backend.metadata && !backend.managed);
    scene.startup_ready = false;
    scene.changing = true;
    policy.poll(36, scene, 128 * 1024, time(4000));
    assert(backend.metadata && !backend.managed && backend.full == 1);
    scene.changing = false;
    policy.poll(60, scene, 256 * 1024, time(5000));
    assert(!backend.managed);
    policy.poll(66, scene, 256 * 1024, time(5600));
    assert(backend.installs == 1);
}

static void partial_empty_sweeps() {
    MemoryCache::RecoveryScan scan;
    for (unsigned i = 0; i < 9; ++i)
        assert(scan.poll(1000, 100, false));
    assert(!scan.poll(1000, 100, false));
    assert(scan.poll(1000, 900, false));
    assert(scan.poll(1000, 100, true));
    assert(scan.poll(1000, 900, false));
    assert(!scan.poll(1000, 100, false));
    assert(scan.poll(1000, 900, false));
    assert(scan.poll(1200, 300, false));
    assert(scan.poll(1200, 800, false));
    assert(!scan.poll(1200, 100, false));
    assert(!scan.poll(1200, 1200, false));
    assert(!scan.poll(0, 0, false));
    assert(scan.poll(SIZE_MAX, SIZE_MAX - 1, false));
    assert(!scan.poll(SIZE_MAX, 2, false));
}

static void partial_sweep_backoff() {
    Backend backend;
    backend.metadata = backend.managed = backend.track_scan = true;
    MemoryCache::Coordinator<Backend> policy(backend);
    MemoryCache::Scene scene{true, false, false, false, 0};
    for (unsigned frame = 600; frame <= 609; ++frame)
        policy.poll(frame, scene, 64 * 1024, time(20000 + frame - 600));
    assert(backend.batches == 10);
    for (unsigned frame = 610; frame < 640; ++frame)
        policy.poll(frame, scene, 64 * 1024, time(20000 + frame - 600));
    assert(backend.batches == 10);
    policy.poll(640, scene, 64 * 1024, time(20259));
    assert(backend.batches == 11);
}

static void loading_tail_reclamation() {
    MemoryCache::LoadingWindow window;
    window.observe(true, 1, 1000);
    window.observe(false, 1, 1006);
    assert(MemoryCache::loading_checkpoint(true, false, 159 * 1024));
    assert(!MemoryCache::loading_checkpoint(false, window.active(1006), 159 * 1024));
    assert(!MemoryCache::loading_checkpoint(false, window.active(1006), 96 * 1024));
    assert(MemoryCache::loading_checkpoint(false, window.active(1006), 96 * 1024 - 1));
    assert(!MemoryCache::loading_checkpoint(false, window.active(1030), 64 * 1024));
    assert(MemoryCache::loading_checkpoint(true, window.active(1030), 159 * 1024));
}

static void loading_repack_headroom() {
    Backend backend;
    backend.metadata = backend.managed = true;
    MemoryCache::Coordinator<Backend> policy(backend);
    MemoryCache::Scene scene{true, true, false, false, 1};
    policy.poll(600, scene, 170 * 1024, time(20000));
    assert(backend.full == 0 && backend.growth == 0);
    policy.poll(606, scene, 140 * 1024, time(20200));
    assert(backend.full == 0 && backend.growth == 1);
    policy.poll(612, scene, 135 * 1024, time(20400));
    assert(backend.full == 1);
}

static void loading_reclaim_headroom() {
    const auto low = MemoryCache::loading_reclaim(136 * 1024 - 1);
    assert(low.grow && low.repack);
    const auto middle = MemoryCache::loading_reclaim(136 * 1024);
    assert(middle.grow && !middle.repack);
    const auto edge = MemoryCache::loading_reclaim(144 * 1024 - 1);
    assert(edge.grow && !edge.repack);
    const auto high = MemoryCache::loading_reclaim(144 * 1024);
    assert(!high.grow && !high.repack);
}

static void reset_window() {
    MemoryCache::LoadingWindow window;
    window.observe(true, 1, 1000);
    assert(window.active(1029) && !window.active(1030));
    window.observe(false, 1, 0);
    assert(!window.active(0));
    window.observe(false, 2, 6);
    assert(window.active(6) && !window.active(36));
}

int main() {
    startup_and_collector_ordering();
    early_startup_and_immediate_continue();
    loading_tail_and_growth_cadence();
    pressure_preserves_headroom_and_bounds_work();
    reset_window();
    partial_empty_sweeps();
    partial_sweep_backoff();
    loading_tail_reclamation();
    loading_reclaim_headroom();
    loading_repack_headroom();
    exhausted_recovery_backoff();
    std::puts("PASS cache startup, collector ordering, loading growth, checkpoint headroom and bounded pressure recovery");
}
