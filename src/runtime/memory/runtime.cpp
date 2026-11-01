#include "managed_codec.h"
#include "runtime.h"
#include "cache_policy.h"
#include "code_residency_profile.h"
#include "discard_free.h"
#include "free_heap.h"
#include "managed_heap.h"
#include "metadata_cache.h"
#include "type_query_hooks.h"
#include "liveness_statics.h"
#include "lazy_metadata.h"
#include "../compressed_pages.h"
#include "../managed/arm64_hook.h"
#include "../managed/scene_window.h"
#include <cstdio>
#include <limits>
#include <pthread.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <atomic>

#include "heap_growth.h"
#include "host_heap.h"
#include "unity_pages.h"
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
extern "C" bool metadata_install_anonymous(const Allocators*, void (*)(const Allocators*), uintptr_t, size_t,
                                           size_t);
extern "C" size_t metadata_anonymous_range(void**);
extern "C" size_t metadata_anonymous_capacity();

using PageCodec = ManagedPageCodec;
using Store = CompressedPages::Store<PageCodec, CompressedPages::NoRestoreScope, 65536>;
using Collector = TypeQueryCollector<Store>;
using Heap = ManagedHeap::Layout<Store, Collector>;
using Growth = HeapGrowth<Store>;
static uintptr_t growth_base;
static void (*original_heap_add)(uintptr_t, size_t);
static void heap_add(uintptr_t address, size_t bytes) {
    if (!Store::active.load(std::memory_order_acquire)) {
        original_heap_add(address, bytes);
        return;
    }
    const auto before = Heap::word(growth_base + 0xde456e0);
    original_heap_add(address, bytes);
    const auto after = Heap::word(growth_base + 0xde456e0);
    if (after == before)
        return;
    if (after != before + 1 || after > 4096)
        Managed::fail("native heap growth count");
    const auto range = growth_base + 0xdc32dd0 + 0x864e0 + before * 16;
    const auto start = Heap::word(range), length = Heap::word(range + 8);
    if (!Growth::observe(start, length))
        std::fprintf(stderr, "Managed heap growth not queued bytes=%zu pages=%zu capacity=%zu\n",
                     size_t(length), Store::count, Store::page_limit);
}

static uintptr_t base;
static void (*original_unmap)(void*, size_t);
static void unmap_free(void* address, size_t length) {
    // The native collector owns this free range and preserves its accounting after the discard.
    if (Store::active.load(std::memory_order_acquire) && Heap::word(base + 0xde452f8) == 4096)
        ManagedHeap::DiscardFree<Store>::prepare(reinterpret_cast<uintptr_t>(address), length);
    original_unmap(address, length);
}
static bool configured;
static void (*register_original)(const Allocators*);
static void register_allocators(const Allocators* callbacks) {
    size_t region;
    std::memcpy(&region, reinterpret_cast<void*>(base + 0xdbffa18), sizeof(region));
    if (configured || (region != 65536 && region != 65504))
        Managed::fail("metadata registration order");
    if (!callbacks || !callbacks->allocate || !callbacks->aligned || !callbacks->release ||
        !callbacks->aligned_release || !callbacks->zero || !callbacks->resize || !callbacks->aligned_resize)
        Managed::fail("metadata allocators");
    if (!metadata_install_anonymous(callbacks, register_original, base + 0x5c02f64, 65504, 128 * 1024 * 1024))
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
    MemoryCache::RecoveryScan metadata_recovery;
    bool metadata_active() const {
        return MetadataCompressedCache::active.load(std::memory_order_acquire);
    }
    bool managed_active() const {
        return Store::active.load(std::memory_order_acquire);
    }
    size_t metadata_saving() const {
        return std::max<ssize_t>(0, MetadataCompressedCache::saving_bytes());
    }
    void install_metadata() {
        void* arena = nullptr;
        const auto length = metadata_anonymous_range(&arena);
        if (!MetadataLoadEmulator::initialize(base + 88729552, base + 212490080))
            Managed::fail("metadata executable range");
        const MetadataCompressedCache::Options options{true, true, true, true, 1024};
        if (!MetadataCompressedCache::install(options, arena, length,
                                              Managed::api<void (*)()>("il2cpp_stop_gc_world"),
                                              Managed::api<void (*)()>("il2cpp_start_gc_world"),
                                              metadata_anonymous_capacity(), metadata_anonymous_range))
            Managed::fail("metadata cache installation");
        std::fprintf(stderr, "Metadata cache initialized arena_kib=%zu saving_kib=%zu\n", length / 1024,
                     metadata_saving() / 1024);
    }
    void install_managed() {
        if (!ColdManagedCodec::initialize())
            Managed::fail("managed codec workspace");
        Heap::install(Managed::lookup);
    }
    void grow_managed() {
        Heap::grow(Managed::lookup);
    }
    void repack_managed() {
        Heap::repack();
    }
    void repack_collector() {
        Heap::collector_repack(0);
    }
    void repack_metadata() {
        metadata_recovery = {};
        if (!MetadataCompressedCache::repack(Managed::api<void (*)()>("il2cpp_stop_gc_world"),
                                             Managed::api<void (*)()>("il2cpp_start_gc_world")))
            Managed::fail("metadata cache reclamation");
    }
    bool step_metadata(size_t limit, uint64_t budget) {
        MetadataCompressedCache::RepackStep result;
        if (!MetadataCompressedCache::repack_step(Managed::api<void (*)()>("il2cpp_stop_gc_world"),
                                                  Managed::api<void (*)()>("il2cpp_start_gc_world"), limit,
                                                  budget, result))
            Managed::fail("metadata cache batch");
        return metadata_recovery.poll(MetadataCompressedCache::count.load(), result.scanned,
                                      result.added || result.compacted);
    }
};

static bool prepare_cold_dictionary() {
    constexpr size_t samples = 32, minimum = 16384;
    auto buffer = static_cast<char*>(mmap(nullptr, samples * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (buffer == MAP_FAILED)
        return false;
    size_t candidates = 0, taken = 0;
    {
        Store::Guard lock;
        for (size_t i = 0; i < Store::count; ++i)
            candidates += Store::pages[i].state.load(std::memory_order_acquire) == 1 && Store::pages[i].length > 256;
        if (candidates >= minimum)
            for (size_t i = 0, seen = 0; i < Store::count && taken < samples; ++i) {
                const auto& page = Store::pages[i];
                if (page.state.load(std::memory_order_acquire) != 1 || page.length <= 256)
                    continue;
                if (seen++ != candidates * taken / samples + candidates / (2 * samples))
                    continue;
                if (PageCodec::decode(Store::payload + page.offset, buffer + taken * 4096, page.length, 4096, page.codec) !=
                    4096)
                    Managed::fail("managed dictionary sample");
                ++taken;
            }
    }
    const bool prepared = taken == samples && ColdManagedCodec::prepare_dictionary(buffer, samples * 4096);
    munmap(buffer, samples * 4096);
    if (candidates < minimum)
        return false;
    if (prepared)
        Store::reset_cold_checks();
    std::fprintf(stderr, "Managed cold dictionary prepared=%d samples=%zu candidates=%zu\n", prepared, taken, candidates);
    return true;
}

static std::atomic<bool> worker_stop{false}, worker_loading{false};
static pthread_t worker_thread;
static bool worker_started;
static void* cache_worker(void*) {
    pthread_setname_np(pthread_self(), "DaveMetadata");
    // Unity's main thread is CPU-bound in gameplay; reclamation yields contended cores to it.
    setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 5);
    unsigned tick = 0;
    unsigned long available = 0;
    size_t managed_cursor = 0;
    HostHeap::Allocator host_allocator;
    HostHeap::Reclaimer host_heap(host_allocator);
    while (!worker_stop.load(std::memory_order_acquire)) {
        if (tick % 12 == 0)
            available = available_memory();
        Store::set_refault_pressure(worker_loading.load(std::memory_order_acquire) || available < 96 * 1024);
        host_heap.poll(available, std::chrono::steady_clock::now());
        const bool active = worker_loading.load(std::memory_order_acquire) && available < 192 * 1024;
        MetadataLoadEmulator::enabled.store(active, std::memory_order_release);
        if (active && MetadataCompressedCache::active.load(std::memory_order_acquire)) {
            MetadataCompressedCache::RepackStep result;
            if (!MetadataCompressedCache::repack_concurrent(128, 3000000, result))
                Managed::fail("concurrent metadata reclamation");
        }
        if (Store::active.load(std::memory_order_acquire) && ManagedHeap::CollectorHook::allowed() &&
            available < 224 * 1024 && !Growth::idle())
            Growth::poll(128, 3000000);
        if (available < 192 * 1024 && Store::active.load(std::memory_order_acquire) &&
            ManagedHeap::CollectorHook::allowed()) {
            const auto started = Store::monotonic_ns();
            for (size_t n = 0; n < 128; ++n) {
                size_t index;
                {
                    Store::Guard lock;
                    if (managed_cursor >= Store::count)
                        managed_cursor = 0;
                    index = managed_cursor++;
                }
                Store::compress(index, 5000000000ULL);
                Store::upgrade_cold(index, 5000000000ULL);
                if (Store::monotonic_ns() - started >= 3000000)
                    break;
            }
        }
        UnityPages::poll(available, Store::monotonic_ns());
        static bool dictionary_attempted;
        if (!dictionary_attempted && tick % 250 == 0 && Store::active.load(std::memory_order_acquire) &&
            ManagedHeap::CollectorHook::allowed())
            dictionary_attempted = prepare_cold_dictionary();
        ++tick;
        timespec delay{0, 20000000};
        nanosleep(&delay, nullptr);
    }
    MetadataLoadEmulator::enabled.store(false, std::memory_order_release);
    return nullptr;
}
static void start_cache_worker() {
    if (worker_started)
        Managed::fail("cache worker already started");
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes))
        Managed::fail("cache worker attributes");
    if (pthread_attr_setstacksize(&attributes, 128 * 1024))
        Managed::fail("cache worker stack");
    const int status = pthread_create(&worker_thread, &attributes, cache_worker, nullptr);
    pthread_attr_destroy(&attributes);
    if (status)
        Managed::fail("cache worker creation");
    worker_started = true;
}
static void stop_cache_worker() {
    if (!worker_started)
        return;
    worker_stop.store(true, std::memory_order_release);
    if (pthread_join(worker_thread, nullptr))
        Managed::fail("cache worker join");
    worker_started = false;
}
static Backend backend;

static MemoryCache::Coordinator<Backend> coordinator(backend);
static MemoryCache::Scene scene;
static unsigned current_frame;
static CodeResidency::Set code_residency;
static bool residency_attempted;
static bool free_heap_checked;
static uint64_t free_heap_generation;

static void trim_free_heap(unsigned long available) {
    if (available >= 128 * 1024 || !backend.managed_active() || !Collector::allowed() ||
        Managed::api<bool (*)()>("il2cpp_gc_is_disabled")())
        return;
    const auto generation = Collector::completed.load(std::memory_order_acquire);
    if (free_heap_checked && free_heap_generation == generation)
        return;
    const auto result = ManagedHeap::FreeHeap<Heap>::reclaim(
        base, Managed::api<void (*)()>("il2cpp_stop_gc_world"),
        Managed::api<void (*)()>("il2cpp_start_gc_world"), unmap_free);
    if (!result.valid)
        Managed::fail("free heap geometry");
    free_heap_checked = true;
    free_heap_generation = generation;
    if (result.bytes)
        std::fprintf(stderr, "Managed free heap gc=%llu blocks=%zu bytes=%zu resident_bytes=%zu\n",
                     static_cast<unsigned long long>(generation), result.blocks, result.bytes, result.resident_bytes);
}

void install(Managed::Lookup lookup) {
    Managed::lookup = lookup;
    Store::configure_refault_policy(true, ManagedHeap::CollectorHook::allowed);
    Store::set_refault_pressure(true);
    base = reinterpret_cast<uintptr_t>(Managed::api<void* (*)()>("il2cpp_init")) - 0x5bd45b4;
    const uint32_t unmap_code[] = {0xf81e0ffe, 0xa9014ff4, 0x90041048, 0xf9417d09};
    original_unmap = reinterpret_cast<decltype(original_unmap)>(
        Arm64Hook::install(base + 0x5c3dcc0, unmap_code, reinterpret_cast<void*>(unmap_free)));
    const uint32_t unmap_flags[] = {0x39406748, 0x321f0108, 0x39006748};
    if (std::memcmp(reinterpret_cast<void*>(base + 0x5c3dc84), unmap_flags, sizeof unmap_flags))
        Managed::fail("collector free flags ABI");
    if (!original_unmap)
        Managed::fail("collector unmap ABI");
    Heap::collector_visible = true;
    Heap::collector_fault_restore = true;
    const uint32_t callsite[] = {0xaa1303e0, 0xf9000aa8, 0xd63f0120};
    if (std::memcmp(reinterpret_cast<void*>(base + 0x5c02f58), callsite, sizeof(callsite)))
        Managed::fail("metadata pool ABI");
    const uint32_t registration[] = {0xad408002, 0xb003ffe8, 0x91278108, 0xf9401809};
    register_original = reinterpret_cast<decltype(register_original)>(
        Arm64Hook::install(base + 0x5c02acc, registration, reinterpret_cast<void*>(register_allocators)));
    if (!register_original)
        Managed::fail("metadata registration ABI");
    if (!Growth::initialize())
        Managed::fail("heap growth registry");
    growth_base = reinterpret_cast<uintptr_t>(lookup("il2cpp_init")) - 0x5bd45b4;
    const uint32_t growth_code[] = {0xa9bc67fe, 0xa9015ff8, 0xa90257f6, 0xa9034ff4};
    original_heap_add = reinterpret_cast<decltype(original_heap_add)>(
        MetadataItems::hook(growth_base + 0x5c40c68, growth_code, reinterpret_cast<void*>(heap_add)));
    LivenessClassCache::install(lookup);
    LivenessDispatchCache::install(lookup);
    LivenessStaticCache::install(lookup);
    LivenessClassCache::read_compressed_word = Store::read_cached_word;
    LivenessClassCache::write_compressed_word = Store::write_cached_word;
    LivenessClassCache::clear_compressed_words = Store::clear_cached_words;
    LazyMetadata::install(lookup);
    start_cache_worker();
}

void poll(unsigned frame) {
    current_frame = frame;
    Collector::release_retained();
    if (frame < 30)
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
        if (!backend.metadata_active() && scene.known && !scene.changing) {
            const auto manager =
                Managed::type("UnityEngine.CoreModule", "UnityEngine.SceneManagement", "SceneManager");
            for (const char* name : {"DR_Title_Global", "DR_Lobby"}) {
                void* args[] = {Managed::api<void* (*)(const char*)>("il2cpp_string_new")(name)};
                const auto loaded =
                    Managed::call(Managed::method(manager, "GetSceneByName", 1), nullptr, args);
                if (*static_cast<bool*>(SceneObjects::unbox(
                        Managed::call(Managed::method(Managed::klass(loaded), "get_isLoaded", 0),
                                      SceneObjects::unbox(loaded))))) {
                    scene.startup_ready = true;
                    break;
                }
            }
        }
        available = available_memory();
        // Collections run under the same pressure; size their decode cache from current headroom.
        Store::decoded_limit = std::clamp<size_t>(available > 112 * 1024 ? (available - 112 * 1024) / 4 : 0, 256,
                                                  Store::decoded_capacity);
    }
    coordinator.poll(frame, scene, available, std::chrono::steady_clock::now());
    if (!residency_attempted && backend.metadata_active()) {
        residency_attempted = true;
        const bool active = code_residency.acquire(CodeResidency::profile,
                                                   sizeof(CodeResidency::profile) / sizeof(CodeResidency::profile[0]));
        std::fprintf(stderr, "Code residency active=%d bytes=%zu budget=8388608\n", active, code_residency.bytes());
    }
    worker_loading.store(scene.changing || coordinator.loading(frame), std::memory_order_release);
    if (frame % 6 == 0 && loading())
        trim_free_heap(available);
}

void shutdown() {
    stop_cache_worker();
    if (!code_residency.release())
        Managed::fail("code residency release");
    const auto stats = Store::refault_stats();
    std::fprintf(stderr, "Managed refault policy tracked=%zu rapid=%llu deferred=%llu evicted=%llu pressure_bypasses=%llu\n",
                 stats.tracked, static_cast<unsigned long long>(stats.rapid_faults),
                 static_cast<unsigned long long>(stats.deferred_attempts),
                 static_cast<unsigned long long>(stats.evicted_history),
                 static_cast<unsigned long long>(stats.pressure_bypasses));
}

bool loading() {
    return scene.changing || coordinator.loading(current_frame);
}

unsigned long available_kib() {
    return available_memory();
}

bool reclaim_loading() {
    worker_loading.store(true, std::memory_order_release);
    Store::set_refault_pressure(true);
    if (!backend.metadata_active() || !backend.managed_active())
        return true;
    if (Managed::api<bool (*)()>("il2cpp_gc_is_disabled")() || !ManagedHeap::CollectorHook::allowed())
        return false;
    const auto available = available_memory();
    const auto reclaim = MemoryCache::loading_reclaim(available);
    if (reclaim.grow)
        backend.grow_managed();
    if (reclaim.repack)
        backend.repack_metadata();
    trim_free_heap(available);
    return true;
}
} // namespace MemoryRuntime

extern "C" bool dave_managed_memory_operation(int operation, void* address, size_t length, int protection,
                                              int flags, int fd, int64_t offset, intptr_t* result) {
    if (UnityPages::owns(address, length)) {
        *result = UnityPages::Store::memory_operation(operation, address, length, protection, flags, fd, offset);
        return true;
    }
    if (!MemoryRuntime::Store::active.load(std::memory_order_acquire))
        return false;
    *result =
        MemoryRuntime::Store::memory_operation(operation, address, length, protection, flags, fd, offset);
    return true;
}
extern "C" void dave_guest_io_buffer(const void* address, size_t length) {
    const auto begin = reinterpret_cast<uintptr_t>(address);
    if (!address || !length)
        return;
    if (UnityPages::owns(address, length))
        UnityPages::Store::pin(begin, begin + length);
    if (MemoryRuntime::Store::active.load(std::memory_order_acquire) &&
        begin <= MemoryRuntime::Store::last_address.load(std::memory_order_acquire) + 4095 &&
        begin + length > MemoryRuntime::Store::first_address.load(std::memory_order_acquire))
        MemoryRuntime::Store::pin(begin, begin + length);
}
extern "C" void dave_managed_memory_bridge_ready() {
    MemoryRuntime::Heap::bridge_ready = true;
}
