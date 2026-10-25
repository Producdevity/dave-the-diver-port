#pragma once
#include "../collector_cache.h"
#include "../managed/api.h"
#include "collector_hook.h"
#include "fresh_pages.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <vector>

namespace ManagedHeap {
template <class Store, class Collector = CollectorHook> struct Layout {
    template <class T> static T function(Managed::Lookup lookup, const char* name) {
        auto value = lookup ? lookup(name) : nullptr;
        if (!value)
            Managed::fail(name);
        return reinterpret_cast<T>(value);
    }
    inline static uintptr_t base;
    inline static bool collector_visible, collector_fault_restore;
    inline static bool bridge_ready;
    static uint64_t word(uintptr_t address) {
        return __atomic_load_n(reinterpret_cast<const uint64_t*>(address), __ATOMIC_ACQUIRE);
    }
    static uintptr_t header(uintptr_t block, bool forward = true) {
        const auto arrays = base + 0xdc32dd0;
        const auto sentinel = word(arrays + 0xa8);
        for (unsigned step = 0; step < 128; ++step) {
            const auto key = block >> 22;
            auto index = word(arrays + 0x20e4e0 + (key & 2047) * 8);
            bool found = false;
            for (unsigned chain = 0; chain < 128; ++chain) {
                if (!index)
                    return 0;
                if (word(index + 0x2010) == key || index == sentinel) {
                    found = true;
                    break;
                }
                auto next = word(index + 0x2018);
                if (next == index)
                    return 0;
                index = next;
            }
            if (!found)
                return 0;
            auto result = word(index + ((block >> 12) & 1023) * 8);
            if (result > 4095)
                return result;
            if (!forward)
                return 0;
            if (!result || result > block / 4096)
                return 0;
            block -= result * 4096;
        }
        return 0;
    }
    static bool eligible(uintptr_t address) {
        if (!base || address % 4096)
            return false;
        const auto arrays = base + 0xdc32dd0;
        auto n = word(base + 0xde456e0);
        if (!n || n > 4096)
            return false;
        bool heap = false;
        for (size_t i = 0; i < n; ++i) {
            auto s = word(arrays + 0x864e0 + i * 16), size = word(arrays + 0x864e8 + i * 16);
            if (address >= s && address - s < size) {
                heap = true;
                break;
            }
        }
        if (!heap)
            return false;
        auto h = header(address);
        if (!h)
            return false;
        const auto kind = *reinterpret_cast<const volatile unsigned char*>(h + 24),
                   flags = *reinterpret_cast<const volatile unsigned char*>(h + 25);
        const auto first = word(h + 16), size = word(h + 32), descriptor = word(h + 40);
        const bool owner =
            !(flags & 4) && size && first <= address && address - first < ((size + 4095) & ~uint64_t(4095));
        if (!owner)
            return false;
        if (kind == 0 && descriptor == 0)
            return true;
        return collector_visible && kind == 3 && descriptor == uint64_t(-21) && Collector::allowed();
    }
    static size_t restore_visible() {
        if (!Store::active.load())
            return 0;
        if (collector_fault_restore)
            return 0;
        typename Store::Guard lock;
        size_t restored = 0;
        for (size_t i = 0; i < Store::count; ++i) {
            auto& page = Store::pages[i];
            if (page.state.load() != 1)
                continue;
            auto h = header(page.address);
            if (h && *reinterpret_cast<const volatile unsigned char*>(h + 24) == 0)
                continue;
            Store::restore(page);
            ++restored;
        }
        return restored;
    }
    static void install(Managed::Lookup lookup, bool deferred = false) {
        if (!bridge_ready)
            Managed::fail("managed mapping bridge unavailable");
        if (Store::active.load())
            Managed::fail("managed cache already installed");
        Store::deferred_protection = collector_fault_restore;
        base = reinterpret_cast<uintptr_t>(lookup("il2cpp_init")) - 0x5bd45b4;
        const uint32_t code[] = {0x39406528, 0xf9401136, 0x37100268};
        if (std::memcmp(reinterpret_cast<void*>(base + 0x5c478e0), code, sizeof code))
            Managed::fail("managed heap header ABI");
        auto stop = function<void (*)()>(lookup, "il2cpp_stop_gc_world"),
             start = function<void (*)()>(lookup, "il2cpp_start_gc_world");
        std::vector<uintptr_t> addresses;
        addresses.reserve(Store::page_limit);
        stop();
        if (collector_visible && !Collector::install(base, restore_visible))
            Managed::fail("managed collector callback ABI");
        auto n = word(base + 0xde456e0);
        if (!n || n > 4096)
            Managed::fail("managed heap sections");
        const auto total_pages = heap_bytes() / 4096;
        const bool whole_heap = total_pages <= Store::page_limit;
        for (size_t i = 0; i < n; ++i) {
            auto s = word(base + 0xdc32dd0 + 0x864e0 + i * 16), bytes = word(base + 0xdc32dd0 + 0x864e8 + i * 16);
            if (s % 4096 || bytes % 4096 || bytes > 128 * 1024 * 1024)
                Managed::fail("managed heap section bounds");
            for (size_t off = 0; off < bytes; off += 4096)
                if (whole_heap || eligible(s + off)) {
                    if (addresses.size() == Store::page_limit)
                        Managed::fail("managed page capacity");
                    addresses.push_back(s + off);
                }
        }
        start();
        std::sort(addresses.begin(), addresses.end());
        if (!Store::install(addresses.data(), addresses.size(), eligible))
            Managed::fail("managed page store initialization");
        std::fprintf(stderr, "Managed heap registry pages=%zu heap_pages=%llu whole_heap=%d\n",
                     addresses.size(), static_cast<unsigned long long>(total_pages), whole_heap);
        if (!deferred)
            for (size_t i = 0; i < addresses.size(); ++i)
                Store::compress(i);
    }
    static void repack() {
        if (!Store::active.load())
            Managed::fail("managed cache inactive");

        for (size_t i = 0; i < Store::count; ++i)
            Store::compress(i);
        {
            typename Store::Guard lock;
            Store::compact_if_fragmented_locked(1024 * 1024);
        }
    }
    using CollectorRepack = CollectorCache::Repack<Store>;
    static bool typed_page(uintptr_t address) {
        auto h = header(address);
        return h && *reinterpret_cast<const volatile unsigned char*>(h + 24) == 3 && eligible(address);
    }
    static void collector_repack(unsigned) {
        if (!collector_visible)
            return;
        CollectorRepack::poll(Collector::completed.load(), Collector::allowed(), typed_page);
    }
    using Fresh = FreshPages<Store>;
    static void grow(Managed::Lookup lookup, bool fresh_only = false) {
        if (!Store::active.load())
            Managed::fail("managed growth inactive");
        auto stop = function<void (*)()>(lookup, "il2cpp_stop_gc_world"),
             start = function<void (*)()>(lookup, "il2cpp_start_gc_world");
        std::vector<uintptr_t> addresses;
        addresses.reserve(Store::page_limit);
        {
            typename Store::Guard lock;
            for (size_t i = 0; i < Store::count; ++i)
                addresses.push_back(Store::pages[i].address);
        }
        const size_t old = addresses.size();
        if (collector_visible)
            restore_visible();
        stop();
        auto n = word(base + 0xde456e0);
        if (!n || n > 4096)
            Managed::fail("managed growth sections");
        for (size_t i = 0; i < n && addresses.size() < Store::page_limit; ++i) {
            auto address = word(base + 0xdc32dd0 + 0x864e0 + i * 16), bytes = word(base + 0xdc32dd0 + 0x864e8 + i * 16);
            if (address % 4096 || bytes % 4096 || bytes > 128 * 1024 * 1024)
                Managed::fail("managed growth bounds");
            for (size_t off = 0; off < bytes && addresses.size() < Store::page_limit; off += 4096) {
                auto page = address + off;
                if (eligible(page) && !std::binary_search(addresses.begin(), addresses.begin() + old, page))
                    addresses.push_back(page);
            }
        }
        if (fresh_only && !Fresh::schedule(addresses.data() + old, addresses.size() - old))
            Managed::fail("managed fresh queue busy");
        if (addresses.size() != old) {
            std::sort(addresses.begin(), addresses.end());
            addresses.erase(std::unique(addresses.begin(), addresses.end()), addresses.end());
            size_t added = 0;
            if (!Store::extend(addresses.data(), addresses.size(), added))
                Managed::fail("managed growth extension");
        }
        start();
        if (!fresh_only)
            repack();
    }
    static uint64_t heap_bytes() {
        auto n = word(base + 0xde456e0);
        if (!n || n > 4096)
            return 0;
        uint64_t bytes = 0;
        for (size_t i = 0; i < n; ++i)
            bytes += word(base + 0xdc32dd0 + 0x864e8 + i * 16);
        return bytes;
    }
};
} // namespace ManagedHeap
