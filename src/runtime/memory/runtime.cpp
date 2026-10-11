#include "runtime.h"
#include "cache_policy.h"
#include "managed_heap.h"
#include "metadata_cache.h"
#include "liveness_statics.h"
#include "lazy_metadata.h"
#include "../compressed_pages.h"
#include "../managed/arm64_hook.h"
#include "../managed/scene_window.h"
#include <cstdio>
#include <limits>

namespace MemoryRuntime {
struct Allocators {
    void* (*allocate)(size_t);
    void* (*aligned)(size_t, size_t);
    void (*release)(void*);
    void (*aligned_release)(void*);
    void* (*zero)(size_t, size_t);
    void* (*resize)(void*, size_t);
    void* (*aligned_resize)(void*, size_t, size_t);
};
extern "C" bool metadata_install_anonymous(const Allocators*, void (*)(const Allocators*), uintptr_t, size_t, size_t);
extern "C" size_t metadata_anonymous_range(void**);
extern "C" size_t metadata_anonymous_capacity();

struct PageCodec {
    static int compress(const char* source, char* target, int size, int capacity) {
        return LZ4_compress_default(source, target, size, capacity);
    }
    static int decode(const char* source, char* target, int size, int capacity) {
        return LZ4_decompress_safe(source, target, size, capacity);
    }
};
using Store = CompressedPages::Store<PageCodec>;
using Heap = ManagedHeap::Layout<Store>;
static uintptr_t base;
static bool configured;
static void (*register_original)(const Allocators*);
static void register_allocators(const Allocators* callbacks) {
    size_t region;
    std::memcpy(&region, reinterpret_cast<void*>(base + 0xcef6710), sizeof(region));
    if (configured || (region != 65536 && region != 65504))
        Managed::fail("metadata registration order");
    if (!callbacks || !callbacks->allocate || !callbacks->aligned || !callbacks->release ||
        !callbacks->aligned_release || !callbacks->zero || !callbacks->resize || !callbacks->aligned_resize)
        Managed::fail("metadata allocators");
    if (!metadata_install_anonymous(callbacks, register_original, base + 0x559c1f8, 65504, 128 * 1024 * 1024))
        Managed::fail("metadata anonymous arena");
    configured = true;
}

static unsigned long available_memory() {
    unsigned long result = std::numeric_limits<unsigned long>::max();
    if (auto file = std::fopen("/proc/meminfo", "r")) {
        char line[160];
        while (std::fgets(line, sizeof(line), file))
            if (std::sscanf(line, "MemAvailable: %lu kB", &result) == 1)
                break;
        std::fclose(file);
    }
    return result;
}

struct Backend {
    bool metadata_active() const { return MetadataCompressedCache::active.load(std::memory_order_acquire); }
    bool managed_active() const { return Store::active.load(std::memory_order_acquire); }
    size_t metadata_saving() const { return std::max<ssize_t>(0, MetadataCompressedCache::saving_bytes()); }
    void install_metadata() {
        void* arena = nullptr;
        const auto length = metadata_anonymous_range(&arena);
        const MetadataCompressedCache::Options options{true, true, true, true};
        if (!MetadataCompressedCache::install(options, arena, length, Managed::api<void (*)()>("il2cpp_stop_gc_world"),
                                              Managed::api<void (*)()>("il2cpp_start_gc_world"),
                                              metadata_anonymous_capacity(), metadata_anonymous_range))
            Managed::fail("metadata cache installation");
        std::fprintf(stderr, "Metadata cache initialized arena_kib=%zu saving_kib=%zu\n", length / 1024,
                     metadata_saving() / 1024);
    }
    void install_managed() { Heap::install(Managed::lookup); }
    void grow_managed() { Heap::grow(Managed::lookup); }
    void repack_managed() { Heap::repack(); }
    void repack_collector() { Heap::collector_repack(0); }
    void repack_metadata() {
        if (!MetadataCompressedCache::repack(Managed::api<void (*)()>("il2cpp_stop_gc_world"),
                                             Managed::api<void (*)()>("il2cpp_start_gc_world")))
            Managed::fail("metadata cache reclamation");
    }
    void step_metadata(size_t limit, uint64_t budget) {
        MetadataCompressedCache::RepackStep result;
        if (!MetadataCompressedCache::repack_step(Managed::api<void (*)()>("il2cpp_stop_gc_world"),
                                                  Managed::api<void (*)()>("il2cpp_start_gc_world"), limit, budget,
                                                  result))
            Managed::fail("metadata cache batch");
    }
};
static Backend backend;
static MemoryCache::Coordinator<Backend> coordinator(backend);
static MemoryCache::Scene scene;
static unsigned current_frame;

void install(Managed::Lookup lookup) {
    Managed::lookup = lookup;
    base = reinterpret_cast<uintptr_t>(Managed::api<void* (*)()>("il2cpp_init")) - 0x556d93c;
    Heap::collector_visible = true;
    Heap::collector_fault_restore = true;
    const uint32_t callsite[] = {0xaa1303e0, 0xf9000aa8, 0xd63f0120};
    if (std::memcmp(reinterpret_cast<void*>(base + 0x559c1ec), callsite, sizeof(callsite)))
        Managed::fail("metadata pool ABI");
    const uint32_t registration[] = {0xad408002, 0xf003cac8, 0x911b6108, 0xf9401809};
    register_original = reinterpret_cast<decltype(register_original)>(
        Arm64Hook::install(base + 0x559bd60, registration, reinterpret_cast<void*>(register_allocators)));
    if (!register_original)
        Managed::fail("metadata registration ABI");
    LivenessClassCache::install(lookup);
    LivenessDispatchCache::install(lookup);
    LivenessStaticCache::install(lookup);
    LivenessClassCache::read_compressed_word = [](uintptr_t address, uint64_t& value) {
        if (!Store::read_cached_word(address, value))
            return false;
        Store::clear_cached_words();
        return true;
    };
    LazyMetadata::install(lookup);
}

void poll(unsigned frame) {
    current_frame = frame;
    if (frame < 600)
        return;
    static unsigned long available = std::numeric_limits<unsigned long>::max();
    if (frame % 6 == 0) {
        scene = {};
        scene.collector_disabled = Managed::api<bool (*)()>("il2cpp_gc_is_disabled")();
        scene.generation = SceneResidency::cache_generation;
        if (auto loader = SceneWindow::scene_loader()) {
            scene.known = true;
            scene.changing = *static_cast<bool*>(SceneObjects::unbox(
                Managed::call(Managed::method(Managed::klass(loader), "get_IsChangingScene", 0), loader)));
        }
        if (!backend.metadata_active() && frame % 30 == 0 && scene.known && !scene.changing) {
            const auto manager = Managed::type("UnityEngine.CoreModule", "UnityEngine.SceneManagement", "SceneManager");
            for (const char* name : {"DR_Title_Global", "DR_Lobby"}) {
                void* args[] = {Managed::api<void* (*)(const char*)>("il2cpp_string_new")(name)};
                const auto loaded = Managed::call(Managed::method(manager, "GetSceneByName", 1), nullptr, args);
                if (*static_cast<bool*>(SceneObjects::unbox(Managed::call(
                        Managed::method(Managed::klass(loaded), "get_isLoaded", 0), SceneObjects::unbox(loaded))))) {
                    scene.startup_ready = true;
                    break;
                }
            }
        }
        available = available_memory();
    }
    coordinator.poll(frame, scene, available, std::chrono::steady_clock::now());
}

bool loading() { return scene.changing || coordinator.loading(current_frame); }

bool reclaim_loading() {
    if (!backend.metadata_active() || !backend.managed_active())
        return true;
    if (Managed::api<bool (*)()>("il2cpp_gc_is_disabled")() || !ManagedHeap::CollectorHook::allowed())
        return false;
    const auto count = Store::count;
    backend.grow_managed();
    if (count == Store::count)
        backend.repack_managed();
    backend.repack_metadata();
    return true;
}
} // namespace MemoryRuntime

extern "C" bool dave_managed_memory_operation(int operation, void* address, size_t length, int protection, int flags,
                                              int fd, int64_t offset, intptr_t* result) {
    if (!MemoryRuntime::Store::active.load(std::memory_order_acquire))
        return false;
    *result = MemoryRuntime::Store::memory_operation(operation, address, length, protection, flags, fd, offset);
    return true;
}
extern "C" void dave_managed_memory_bridge_ready() { MemoryRuntime::Heap::bridge_ready = true; }
