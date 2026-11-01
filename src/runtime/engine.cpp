#include "memory/unity_pages.h"
#include "android/runtime.h"
#include "android/graphics.h"
#include "managed/player_settings.h"
#include "managed/publisher_logo.h"
#include "engine_loop.h"
#include <vector>
#include "managed/input_registry.h"
#include "managed/volume_registry.h"
#include "managed/material_adapters.h"
#include "managed/purchasing.h"
#include "managed/terrain_dependencies.h"
#include "managed/fish_spawn.h"
#include "managed/effects.h"
#include "navigation/residency.h"
#include "navigation/native_buffers.h"
#include "navigation/updates.h"
#include "ui/typography.h"
#include "ui/streamed_fonts.h"
#include "ui/phone_apps.h"
#include "ui/pause.h"
#include "ui/phone_viewport.h"
#include "ui/restaurant.h"
#include "ui/mission.h"
#include "ui/harpoon.h"
#include "ui/hud_scale.h"
#include "managed/time_settings.h"
#include "managed/spine_visibility.h"
#include "memory/runtime.h"
#include "memory/cache_policy.h"
#include "memory/unity.h"
#include "graphics/runtime.h"
#include "catalogue/runtime.h"
#include "platform/unity_log.h"

static void updateMemoryPressure() {
    static auto next = std::chrono::steady_clock::time_point{};
    static int previous = 1;
    const auto now = std::chrono::steady_clock::now();
    if (now < next) return;
    next = now + std::chrono::seconds(1);
    auto file = std::fopen("/proc/meminfo", "r");
    if (!file) return;
    char line[160];
    unsigned long available = 0;
    bool found = false;
    while (std::fgets(line, sizeof(line), file))
        if (std::sscanf(line, "MemAvailable: %lu kB", &available) == 1) { found = true; break; }
    std::fclose(file);
    if (!found) return;
    const int level = available < 96 * 1024 ? 4 : available < 128 * 1024 ? 3 : available < 192 * 1024 ? 2 : 1;
    if (level == previous) return;
    if (level < previous) {
        const unsigned long boundary = previous == 4 ? 96 : previous == 3 ? 128 : 192;
        if (available < (boundary + 32) * 1024) return;
    }
    dave_android_memory_usage_changed(level);
    previous = level;
}

extern "C" void dave_jni_render(ManagedLookup lookup, void (*ready)(unsigned)) {
    const auto prepared_root = std::string(dave_android_asset_root()) + "/..";
    MemoryRuntime::install(lookup);
    dave_camera_install(lookup);
    CatalogueRuntime::install(lookup, dave_android_asset_root());
    InstanceDependencies::install(lookup);
    TerrainDependencies::install();
    TerrainDependencies::memory_checkpoint = MemoryRuntime::reclaim_loading;
    TerrainDependencies::available_kib = MemoryRuntime::available_kib;
    InstanceDependencies::before_cleanup = MemoryRuntime::reclaim_loading;
    SceneResidency::install(lookup, true);
    SceneWindow::enable();
    SceneWindow::before_load = [] {
        UnityMemory::compact_index();
        return MemoryRuntime::reclaim_loading();
    };
    NavigationResidency::install(lookup);
    NavigationResidency::memory_checkpoint = MemoryRuntime::reclaim_loading;
    NavigationResidency::available_kib = MemoryRuntime::available_kib;
    NavigationNativeData::install(lookup);
    NavigationUpdateWindow::install(lookup);
    SceneWindow::after_operation = [] { NavigationResidency::restore(false); };
    SceneWindow::on_request = NavigationResidency::prepare;
    configureInputRegistry(lookup);
    VolumeRegistry::install(lookup);
    Typography::install(lookup);
    StreamedFonts::install(lookup, prepared_root.c_str());
    PhoneApps::install(lookup, prepared_root.c_str());
    PauseUI::install(lookup);
    PauseUI::memory_checkpoint = MemoryRuntime::reclaim_loading;
    FishResidency::loading_memory_checkpoint = MemoryRuntime::reclaim_loading;
    FishResidency::loading_checkpoint_allowed = [](bool changing, unsigned long available) {
        return MemoryCache::loading_checkpoint(changing, MemoryRuntime::loading(), available);
    };
    FishResidency::install(lookup, prepared_root.c_str());
    FishAsyncSpawn::install(lookup);
    SpineVisibility::install(lookup);
    SceneEffects::install(lookup, prepared_root.c_str());
    RestaurantUI::install(lookup);
    MissionUI::install(lookup);
    HarpoonUI::install(lookup, dave_android_asset_root());
    struct Backend {
        ManagedLookup lookup;
        void (*ready)(unsigned);
        void prepare_surface() { dave_android_prepare_surface(); }
        void start_renderer() {
            pthread_setname_np(pthread_self(), "UnityMain");
            if (!dave_android_start_renderer()) _exit(92);
        }
        void push_frame() { dave_android_push_frame(); }
        void pop_frame() { dave_android_pop_frame(); }
        bool render_frame() { return dave_android_render_frame(); }
        void after_frame(unsigned frame) {
            static bool logo_completed;
            if (!logo_completed && frame >= 30 && frame % 30 == 0)
                logo_completed = completeUnavailablePublisherLogo(lookup);
            if (frame == 0) {
                configureMaterialAdapters(lookup);
                configureManagedSettings(lookup, dave_android_asset_root());
                if (ready) ready(frame);
            }
            if (frame == 600) configureInputLayoutCache(lookup, false);
            if (frame % 30 == 0) finishUnavailablePurchasing(lookup);
            MemoryRuntime::poll(frame);
            dave_camera_poll(frame);
            InstanceDependencies::poll(frame);
            SceneWindow::poll(frame);
            TerrainDependencies::poll(frame);
            FishResidency::poll(frame);
            FishAsyncSpawn::poll(frame);
            SceneEffects::poll(frame);
            PhoneApps::poll(frame);
            PauseUI::poll(frame);
            if (frame % 30 == 0) PhoneViewport::poll();
            HudScale::poll(frame);
            TimeSettings::poll(frame);
        }
        void stop_renderer() {
            MemoryRuntime::shutdown();
            PauseUI::shutdown();
            SceneEffects::shutdown();
            FishAsyncSpawn::shutdown();
            FishResidency::shutdown();
            NavigationUpdateWindow::shutdown();
            NavigationNativeData::shutdown();
            PhoneViewport::restore();
            dave_camera_shutdown();
            configureInputLayoutCache(lookup, false);
            dave_android_stop_renderer(dave_graphics_release_thread);
        }
        bool poll_ui(bool initialized) {
            return dave_android_poll_ui(initialized, initialized ? updateMemoryPressure : nullptr);
        }
        void stop_workers() { dave_android_stop_workers(); }
    } backend{lookup, ready};
    Engine::run(backend);
}

extern "C" void dave_unity_memory_base(uintptr_t base) {
    UnityMemory::install(base);
    if (!UnityPages::install(base))
        Managed::fail("Unity heap allocator ABI");
    dave_graphics_native_install(base);
    UnityLog::install(base);
}
