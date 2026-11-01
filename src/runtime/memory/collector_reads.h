#pragma once
#include "collector_loads.h"
#include "collector_hook.h"
#include "../managed/api.h"
#include <cstdio>

template <class Store> struct ReadThroughCollector : ManagedHeap::CollectorHook {
    inline static std::atomic<uint64_t> reads{0};
    static uint64_t read_word(uintptr_t address) {
        uint64_t value;
        if (collecting.load(std::memory_order_acquire) &&
            (Store::read_cached_word(address, value) ||
             MetadataCompressedCache::read_cached_word(address, value))) {
            reads.fetch_add(1, std::memory_order_relaxed);
            return value;
        }
        asm volatile("ldr %0, [%1]" : "=r"(value) : "r"(address) : "memory");
        return value;
    }
    inline static std::atomic<uint64_t> comparison_reads{0};
    static uint64_t read_comparison(uintptr_t address) {
        uint64_t value;
        if (MetadataCompressedCache::read_cached_word(address, value)) {
            comparison_reads.fetch_add(1, std::memory_order_relaxed);
            return value;
        }
        asm volatile("ldr %0, [%1]" : "=r"(value) : "r"(address) : "memory");
        return value;
    }
    static void configure_fast_path() {
        static_assert(decltype(Store::read_snapshot)::table_entries == 4096, "collector_loads.h hashes 4096 entries");
        const auto layout = Store::read_snapshot.layout();
        dave_gc_fast = {&collecting,
                        layout.epoch,
                        layout.published,
                        layout.table,
                        layout.sequence,
                        Store::decoded_pages[0].bytes,
                        sizeof(typename Store::DecodedPage),
                        0,
                        &Store::active,
                        &Store::first_address,
                        &Store::last_address,
                        Store::compressed_hints.data(),
                        decltype(Store::compressed_hints)::bucket_count - 1,
                        &MetadataCompressedCache::active,
                        &MetadataCompressedCache::arena,
                        &MetadataCompressedCache::count,
                        0};
    }
    inline static std::atomic<bool> retained{false};
    static void release_retained() {
        if (!retained.load(std::memory_order_acquire) || collecting.load(std::memory_order_acquire))
            return;
        retained.store(false, std::memory_order_release);
        if (Store::active.load())
            Store::clear_cached_words();
        if (MetadataCompressedCache::active.load())
            MetadataCompressedCache::clear_cached_words();
    }
    inline static uint64_t pass_started_ns, pass_decodes, pass_reads, pass_fast, pass_direct;
    inline static uint64_t metadata_reads, metadata_decodes;
    inline static size_t pass_cache;
    static void event(unsigned value) {
        if (value == 0) {
            if (Store::active.load())
                Store::clear_cached_words();
            if (MetadataCompressedCache::active.load())
                MetadataCompressedCache::clear_cached_words();
            pass_started_ns = Store::monotonic_ns();
            pass_decodes = Store::decodes.load(std::memory_order_relaxed);
            pass_reads = reads.load(std::memory_order_relaxed);
            pass_fast = dave_gc_fast.hits;
            pass_direct = dave_gc_fast.direct;
            pass_cache = Store::pass_limit;
        }
        ManagedHeap::CollectorHook::event(value);
        if (value == 4) {
            // Unity walks object liveness over the same pages right after its collections, in the
            // same frame; the decoded pages are released by the next frame's release_retained().
            retained.store(true, std::memory_order_release);
            const auto now = Store::monotonic_ns();
            // Metadata word counts cover the previous liveness walk and this pass.
            const struct {
                uint64_t reads, decodes;
            } words{MetadataCompressedCache::word_reads.load(std::memory_order_relaxed),
                    MetadataCompressedCache::word_decodes.load(std::memory_order_relaxed)};
            std::fprintf(stderr,
                         "Collector pass ms=%llu decodes=%llu cached_reads=%llu fast_hits=%llu direct=%llu "
                         "cache_pages=%zu metadata_reads=%llu metadata_decodes=%llu at=%llu.%03llu\n",
                         static_cast<unsigned long long>((now - pass_started_ns) / 1000000),
                         static_cast<unsigned long long>(Store::decodes.load(std::memory_order_relaxed) - pass_decodes),
                         static_cast<unsigned long long>(reads.load(std::memory_order_relaxed) - pass_reads),
                         static_cast<unsigned long long>(dave_gc_fast.hits - pass_fast),
                         static_cast<unsigned long long>(dave_gc_fast.direct - pass_direct), pass_cache,
                         static_cast<unsigned long long>(words.reads - metadata_reads),
                         static_cast<unsigned long long>(words.decodes - metadata_decodes),
                         static_cast<unsigned long long>(now / 1000000000),
                         static_cast<unsigned long long>(now / 1000000 % 1000));
            metadata_reads = words.reads;
            metadata_decodes = words.decodes;
        }
    }
    static bool install(uintptr_t module, Restore restore_pages) {
        if (*reinterpret_cast<const uint32_t*>(module + 0x5bf00a8) != 0xf940012b)
            return false;
        const uint32_t load[] = {0xf94002ea, 0xb40000aa, 0xcb080148, 0xd1003508, 0xf9400108};
        const uint32_t scan[] = {0xf94002f8, 0xeb1c031f, 0x54ffff43};
        if (*reinterpret_cast<const uint32_t*>(module + 0x5c42bc8) != 0xf9400108 ||
            std::memcmp(reinterpret_cast<void*>(module + 0x5c42bb8), load, sizeof load) ||
            std::memcmp(reinterpret_cast<void*>(module + 0x5c42c0c), scan, sizeof scan))
            return false;
        if (!ManagedHeap::CollectorHook::install(module, restore_pages))
            return false;
        auto slot = reinterpret_cast<Callback*>(module + 0xde45780);
        if (*slot != ManagedHeap::CollectorHook::event)
            return false;
        *slot = event;
        configure_fast_path();
        CollectorLoadHooks::install(module + 0x5c42bb8, module + 0x5c42c0c, read_word,
                                    CollectorLoadHooks::reserved_gap(module), module + 0x5c42bc8,
                                    module + 0x5bf00a8, read_comparison);
        return true;
    }
};
