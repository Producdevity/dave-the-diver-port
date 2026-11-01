#pragma once
#include "page_codec.h"
#include "metadata_loads.h"
#include "metadata_lock.h"
#include "page_faults.h"
#include "../restore_pages.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>
#include <signal.h>
#include <sys/mman.h>
#include <time.h>
namespace MetadataCompressedCache {
struct Options {
    bool zstd = false;
    bool dictionary = false;
    bool cold_upgrade = false;
    bool compact_fragmentation = false;
    size_t recent_pages = 0;
};
static Options options;
static_assert(std::atomic<unsigned char>::is_always_lock_free && std::atomic<unsigned>::is_always_lock_free,
              "fault atomics");
struct Page {
    std::atomic<unsigned char> state{0};
    unsigned char codec = 0;
    bool retained = false;
    unsigned offset = 0;
    unsigned short length = 0;
    uint64_t version = 0;
    unsigned emulated_reads = 0;
};
static char* arena;
static char* encoded;
static Page* pages;
static unsigned* order;
static std::atomic<unsigned>* references;
static std::atomic<size_t> count{0};
static size_t capacity_pages, encoded_size, encoded_pages;
static size_t retained_pages;
static unsigned* recent;
static size_t recent_cursor;
static std::atomic_flag recent_lock = ATOMIC_FLAG_INIT;
static size_t (*current_range)(void**);
static std::atomic<size_t> restored{0}, freed_encoded{0}, live_encoded{0};
static std::atomic<bool> active{false}, packing{false};
static std::atomic<unsigned> decoders{0};
static std::atomic_flag packer = ATOMIC_FLAG_INIT;
static RestorePages::Pool restore_pages;
using WorldGuard = MetadataCacheLock::WorldGuard;
struct PackerGuard : MetadataCacheLock::PackerGuard {
    PackerGuard() : MetadataCacheLock::PackerGuard(packer) {}
};
static struct sigaction previous;
static void retain(size_t index) {
    if (!options.recent_pages)
        return;
    while (recent_lock.test_and_set(std::memory_order_acquire))
        syscall(SYS_sched_yield);
    if (!pages[index].retained) {
        if (retained_pages == options.recent_pages)
            pages[recent[recent_cursor]].retained = false;
        else
            ++retained_pages;
        recent[recent_cursor] = static_cast<unsigned>(index);
        recent_cursor = (recent_cursor + 1) % options.recent_pages;
        pages[index].retained = true;
    }
    recent_lock.clear(std::memory_order_release);
}
[[noreturn]] static void failed() {
    const char text[] = "Metadata cache fault failure\n";
    syscall(SYS_write, 2, text, sizeof(text) - 1);
    _exit(93);
}
static void chain(int signal, siginfo_t* info, void* context) {
    if (previous.sa_handler != SIG_DFL && previous.sa_handler != SIG_IGN) {
        if (previous.sa_flags & SA_SIGINFO)
            previous.sa_sigaction(signal, info, context);
        else
            previous.sa_handler(signal);
        return;
    }
    sigaction(signal, &previous, nullptr);
    syscall(SYS_tgkill, getpid(), syscall(SYS_gettid), signal);
}
static void fault(int signal, siginfo_t* info, void* context) {
    const uintptr_t address = reinterpret_cast<uintptr_t>(info->si_addr),
                    base = reinterpret_cast<uintptr_t>(arena);
    if (!active.load(std::memory_order_acquire) || !PageFaults::protection(info) || address < base ||
        address - base >= count * 4096) {
        chain(signal, info, context);
        return;
    }
    for (;;) {
        while (packing.load(std::memory_order_acquire))
            syscall(SYS_sched_yield);
        decoders.fetch_add(1, std::memory_order_acq_rel);
        if (!packing.load(std::memory_order_acquire))
            break;
        decoders.fetch_sub(1, std::memory_order_release);
    }
    const size_t index = (address - base) / 4096;
    auto& page = pages[index];
    unsigned char expected = 1;
    if (!page.state.compare_exchange_strong(expected, 2, std::memory_order_acq_rel)) {
        while (page.state.load(std::memory_order_acquire) == 2)
            syscall(SYS_sched_yield);
        decoders.fetch_sub(1, std::memory_order_release);
        return;
    }
    if (page.emulated_reads < (options.recent_pages ? 16u : 1024u) && MetadataLoadEmulator::execute(
                                          context, address, base + index * 4096, page.version,
                                          [&](char* bytes) {
                                              return MetadataPageCodec::decode(encoded + page.offset,
                                                                               page.length, bytes,
                                                                               page.codec) == 4096;
                                          })) {
        ++page.emulated_reads;
        page.state.store(1, std::memory_order_release);
        decoders.fetch_sub(1, std::memory_order_release);
        return;
    }
    void* scratch = restore_pages.take();
    if (scratch == MAP_FAILED)
        failed();
    if (MetadataPageCodec::decode(encoded + page.offset, page.length, static_cast<char*>(scratch),
                                  page.codec) != 4096)
        failed();
    {
        void* moved = reinterpret_cast<void*>(
            syscall(SYS_mremap, scratch, 4096, 4096, MREMAP_FIXED | MREMAP_MAYMOVE, arena + index * 4096));
        if (moved != arena + index * 4096)
            failed();
    }
    const size_t first = page.offset / 4096, last = (page.offset + page.length - 1) / 4096;
    for (size_t i = first; i <= last; ++i)
        if (references[i].fetch_sub(1, std::memory_order_acq_rel) == 1) {
            if (syscall(SYS_madvise, encoded + i * 4096, 4096, MADV_DONTNEED))
                failed();
            freed_encoded.fetch_add(1, std::memory_order_relaxed);
        }
    if (live_encoded.fetch_sub(page.length, std::memory_order_relaxed) < page.length)
        failed();
    restored.fetch_add(1, std::memory_order_relaxed);
    retain(index);
    page.state.store(0, std::memory_order_release);
    decoders.fetch_sub(1, std::memory_order_release);
}
static bool install(const Options& configuration, void* pointer, size_t length, void (*stop)(),
                    void (*start)(), size_t capacity = 0, size_t (*range)(void**) = nullptr) {
    if (!capacity)
        capacity = length;
    if (capacity < length || capacity % 4096 || capacity > 128 * 1024 * 1024 ||
        configuration.recent_pages > length / 4096)
        return false;
    if (active.load() || !pointer || reinterpret_cast<uintptr_t>(pointer) % 4096 || !length ||
        length % 4096 || length > 128 * 1024 * 1024 || !stop || !start || sysconf(_SC_PAGESIZE) != 4096 ||
        (configuration.dictionary && (!configuration.zstd || length < 65536)))
        return false;
    if (!MetadataPageCodec::initialize(configuration.zstd))
        return false;
    options = configuration;
    if (options.recent_pages) {
        recent = static_cast<unsigned*>(mmap(nullptr, options.recent_pages * sizeof(unsigned),
                                             PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        if (recent == MAP_FAILED)
            return false;
    }
    arena = static_cast<char*>(pointer);
    count = length / 4096;
    capacity_pages = capacity / 4096;
    current_range = range;
    encoded = static_cast<char*>(
        mmap(nullptr, capacity, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    pages = static_cast<Page*>(mmap(nullptr, capacity_pages * sizeof(Page), PROT_READ | PROT_WRITE,
                                    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    references =
        static_cast<std::atomic<unsigned>*>(mmap(nullptr, capacity_pages * sizeof(*references),
                                                 PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    order = static_cast<unsigned*>(mmap(nullptr, capacity_pages * sizeof(*order), PROT_READ | PROT_WRITE,
                                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (encoded == MAP_FAILED || pages == MAP_FAILED || references == MAP_FAILED || order == MAP_FAILED)
        return false;
    for (size_t i = 0; i < capacity_pages; ++i) {
        new (pages + i) Page();
        new (references + i) std::atomic<unsigned>(0);
    }
    struct sigaction action{};
    action.sa_sigaction = fault;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigfillset(&action.sa_mask);
    if (sigaction(SIGSEGV, &action, &previous))
        return false;
    alignas(8) char compressed[4096 + 64], decoded[4096];
    bool valid = true;
    WorldGuard world(stop, start);
    PackerGuard guard;
    packing.store(true, std::memory_order_release);
    if (!MetadataPageCodec::prepare_dictionary(arena, length, options.dictionary)) {
        packing.store(false, std::memory_order_release);
        return false;
    }
    active.store(true, std::memory_order_release);
    for (size_t i = 0; i < count; ++i) {
        const unsigned char codec = MetadataPageCodec::zstd;
        const int n = MetadataPageCodec::compress(arena + i * 4096, compressed, sizeof compressed);
        if (n <= 0 || MetadataPageCodec::decode(compressed, n, decoded, codec) != 4096 ||
            std::memcmp(arena + i * 4096, decoded, 4096)) {
            valid = false;
            break;
        }
        if (n >= 4096)
            continue;
        auto& page = pages[i];
        page.offset = static_cast<unsigned>(encoded_size);
        page.length = static_cast<unsigned short>(n);
        page.codec = codec;
        ++page.version;
        page.emulated_reads = 0;
        std::memcpy(encoded + encoded_size, compressed, n);
        for (size_t j = encoded_size / 4096; j <= (encoded_size + n - 1) / 4096; ++j)
            references[j].fetch_add(1, std::memory_order_relaxed);
        live_encoded.fetch_add(n, std::memory_order_relaxed);
        encoded_size += n;
        ++encoded_pages;
        page.state.store(1, std::memory_order_release);
        void* replaced =
            mmap(arena + i * 4096, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
        if (replaced != arena + i * 4096) {
            valid = false;
            break;
        }
    }
    packing.store(false, std::memory_order_release);
    return valid;
}
static size_t storage_bytes() {
    return ((encoded_size + 4095) / 4096 - freed_encoded.load()) * 4096;
}
static size_t fragmentation_bytes() {
    const auto payload = live_encoded.load(std::memory_order_relaxed);
    const auto needed = (payload + 4095) / 4096 * 4096, storage = storage_bytes();
    return storage > needed ? storage - needed : 0;
}
static ssize_t saving_bytes() {
    PackerGuard guard;
    const auto decoded = restored.load();
    return ssize_t((encoded_pages - decoded) * 4096) - ssize_t(storage_bytes()) -
           ssize_t(capacity_pages * (sizeof(Page) + sizeof(*references) + sizeof(*order)) +
                   MetadataPageCodec::workspace_bytes);
}
static size_t compact_locked() {
    const auto old_length = (encoded_size + 4095) / 4096 * 4096;
    size_t destination = 0, n = 0;
    for (size_t i = 0; i < count; ++i) {
        references[i].store(0, std::memory_order_relaxed);
        if (pages[i].state.load(std::memory_order_acquire) == 1)
            order[n++] = static_cast<unsigned>(i);
    }
    std::sort(order, order + n, [](unsigned a, unsigned b) { return pages[a].offset < pages[b].offset; });
    for (size_t i = 0; i < n; ++i) {
        auto& page = pages[order[i]];
        if (destination > page.offset)
            failed();
        std::memmove(encoded + destination, encoded + page.offset, page.length);
        page.offset = destination;
        for (size_t j = destination / 4096; j <= (destination + page.length - 1) / 4096; ++j)
            references[j].fetch_add(1, std::memory_order_relaxed);
        destination += page.length;
    }
    if (destination != live_encoded.load(std::memory_order_relaxed))
        failed();
    encoded_size = destination;
    freed_encoded.store(0, std::memory_order_relaxed);
    const auto end = (destination + 4095) / 4096 * 4096;
    if (end < old_length && syscall(SYS_madvise, encoded + end, old_length - end, MADV_DONTNEED))
        failed();
    return n;
}
static bool refresh_locked() {
    if (!current_range)
        return true;
    void* pointer = nullptr;
    const size_t length = current_range(&pointer);
    const size_t previous = count.load(std::memory_order_acquire);
    if (pointer != arena || length % 4096 || length / 4096 < previous || length / 4096 > capacity_pages)
        return false;
    count.store(length / 4096, std::memory_order_release);
    return true;
}
static bool compact(void (*stop)(), void (*start)()) {
    if (!active.load(std::memory_order_acquire))
        return false;
    WorldGuard world(stop, start);
    PackerGuard guard;
    packing.store(true, std::memory_order_release);
    while (decoders.load(std::memory_order_acquire))
        syscall(SYS_sched_yield);
    if (!refresh_locked()) {
        packing.store(false, std::memory_order_release);
        return false;
    }
    compact_locked();
    packing.store(false, std::memory_order_release);
    return true;
}
static void upgrade_cold_pages_locked() {
    if (!MetadataPageCodec::zstd)
        return;
    alignas(8) char source[4096], compressed[4096 + 64], verified[4096];
    size_t converted = 0, reclaimed = 0;
    for (size_t i = 0; i < count; ++i) {
        auto& page = pages[i];
        if (page.state.load(std::memory_order_acquire) != 1 || page.codec)
            continue;
        if (MetadataPageCodec::decode(encoded + page.offset, page.length, source, false) != 4096)
            failed();
        const int n = MetadataPageCodec::compress(source, compressed, sizeof compressed);
        if (n <= 0)
            failed();
        if (n >= page.length)
            continue;
        if (MetadataPageCodec::decode(compressed, n, verified, true) != 4096 ||
            std::memcmp(source, verified, 4096))
            failed();
        const size_t saved = page.length - size_t(n);
        std::memcpy(encoded + page.offset, compressed, n);
        page.length = static_cast<unsigned short>(n);
        page.codec = 1;
        ++page.version;
        page.emulated_reads = 0;
        live_encoded.fetch_sub(saved, std::memory_order_relaxed);
        reclaimed += saved;
        ++converted;
    }
}
static bool repack(void (*stop)(), void (*start)()) {
    if (!active.load(std::memory_order_acquire))
        return false;
    WorldGuard world(stop, start);
    PackerGuard guard;
    packing.store(true, std::memory_order_release);
    while (decoders.load(std::memory_order_acquire))
        syscall(SYS_sched_yield);
    if (!refresh_locked()) {
        packing.store(false, std::memory_order_release);
        return false;
    }
    upgrade_cold_pages_locked();
    encoded_pages = compact_locked();
    restored.store(0, std::memory_order_relaxed);
    alignas(8) char compressed[4096 + 64], decoded[4096];
    size_t added = 0;
    bool valid = true;
    for (size_t i = 0; i < count; ++i) {
        auto& page = pages[i];
        if (page.state.load(std::memory_order_acquire) == 1 || page.retained)
            continue;
        const unsigned char codec = MetadataPageCodec::zstd;
        const int n = MetadataPageCodec::compress(arena + i * 4096, compressed, sizeof compressed);
        if (n <= 0 || MetadataPageCodec::decode(compressed, n, decoded, codec) != 4096 ||
            std::memcmp(arena + i * 4096, decoded, 4096)) {
            valid = false;
            break;
        }
        if (n >= 4096)
            continue;
        if (encoded_size + size_t(n) > count * 4096)
            failed();
        page.offset = static_cast<unsigned>(encoded_size);
        page.length = static_cast<unsigned short>(n);
        page.codec = codec;
        ++page.version;
        page.emulated_reads = 0;
        std::memcpy(encoded + encoded_size, compressed, n);
        for (size_t j = encoded_size / 4096; j <= (encoded_size + n - 1) / 4096; ++j)
            references[j].fetch_add(1, std::memory_order_relaxed);
        live_encoded.fetch_add(n, std::memory_order_relaxed);
        encoded_size += n;
        ++encoded_pages;
        ++added;
        page.state.store(1, std::memory_order_release);
        void* replaced =
            mmap(arena + i * 4096, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
        if (replaced != arena + i * 4096)
            failed();
    }
    packing.store(false, std::memory_order_release);
    return valid;
}
static size_t cold_cursor;
static void upgrade_cold_step_locked(uint64_t budget_ns, size_t limit) {
    if (!MetadataPageCodec::zstd)
        return;
    const auto started = std::chrono::steady_clock::now();
    alignas(8) char source[4096], compressed[4096 + 64], verified[4096];
    size_t converted = 0, scanned = 0;
    while (scanned < count && converted < limit) {
        if (scanned &&
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started)
                    .count() >= budget_ns)
            break;
        const auto index = cold_cursor;
        cold_cursor = (cold_cursor + 1) % count;
        ++scanned;
        auto& page = pages[index];
        if (page.state.load(std::memory_order_acquire) != 1 || page.codec)
            continue;
        if (MetadataPageCodec::decode(encoded + page.offset, page.length, source, false) != 4096)
            failed();
        const int n = MetadataPageCodec::compress(source, compressed, sizeof compressed);
        if (n <= 0)
            failed();
        if (n >= page.length)
            continue;
        if (MetadataPageCodec::decode(compressed, n, verified, true) != 4096 ||
            std::memcmp(source, verified, 4096))
            failed();
        const size_t old_last = (page.offset + page.length - 1) / 4096,
                     new_last = (page.offset + n - 1) / 4096;
        const size_t saved = page.length - size_t(n);
        std::memcpy(encoded + page.offset, compressed, n);
        page.length = static_cast<unsigned short>(n);
        page.codec = 1;
        ++page.version;
        page.emulated_reads = 0;
        if (live_encoded.fetch_sub(saved, std::memory_order_relaxed) < saved)
            failed();
        for (size_t j = new_last + 1; j <= old_last; ++j)
            if (references[j].fetch_sub(1, std::memory_order_acq_rel) == 1) {
                if (syscall(SYS_madvise, encoded + j * 4096, 4096, MADV_DONTNEED))
                    failed();
                freed_encoded.fetch_add(1, std::memory_order_relaxed);
            }
        ++converted;
    }
}
static size_t step_cursor;
struct RepackStep {
    size_t added = 0, scanned = 0;
    bool compacted = false;
    size_t retained = 0;
    double pause_ms = 0;
};
static bool repack_step(void (*stop)(), void (*start)(), size_t limit, uint64_t budget_ns, RepackStep& result,
                        size_t retain_budget = 0) {
    if (retain_budget)
        return false;
    if (!active.load(std::memory_order_acquire) || !limit)
        return false;
    auto started = std::chrono::steady_clock::now();
    bool valid = true;
    {
        WorldGuard world(stop, start);
        PackerGuard guard;
        packing.store(true, std::memory_order_release);
        while (decoders.load(std::memory_order_acquire))
            syscall(SYS_sched_yield);
        if (!refresh_locked()) {
            packing.store(false, std::memory_order_release);
            return false;
        }
        if (options.cold_upgrade)
            upgrade_cold_step_locked(budget_ns ? std::min<uint64_t>(budget_ns / 3, 1000000) : 1000000, 32);
        if (options.compact_fragmentation && fragmentation_bytes() > 4 * 1024 * 1024) {
            encoded_pages = compact_locked();
            restored.store(0, std::memory_order_relaxed);
            result.compacted = true;
        }
        alignas(8) char compressed[4096 + 64], decoded[4096];
        while (result.scanned < count && result.added < limit) {
            if (result.scanned && budget_ns &&
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() -
                                                                     started)
                        .count() >= budget_ns)
                break;
            size_t i = step_cursor;
            step_cursor = (step_cursor + 1) % count;
            ++result.scanned;
            auto& page = pages[i];
            if (page.state.load(std::memory_order_acquire) == 1 || page.retained)
                continue;
            const unsigned char codec = 0;
            int n = MetadataPageCodec::compress(arena + i * 4096, compressed, sizeof compressed, true);
            if (n <= 0 || MetadataPageCodec::decode(compressed, n, decoded, codec) != 4096 ||
                std::memcmp(arena + i * 4096, decoded, 4096)) {
                valid = false;
                break;
            }
            if (n >= 4096)
                continue;
            if (encoded_size + size_t(n) > count * 4096) {
                encoded_pages = compact_locked();
                restored.store(0, std::memory_order_relaxed);
                result.compacted = true;
                if (encoded_size + size_t(n) > count * 4096) {
                    valid = false;
                    break;
                }
            }
            const size_t old_pages = (encoded_size + 4095) / 4096;
            page.offset = static_cast<unsigned>(encoded_size);
            page.length = static_cast<unsigned short>(n);
            page.codec = codec;
            ++page.version;
            page.emulated_reads = 0;
            std::memcpy(encoded + encoded_size, compressed, n);
            for (size_t j = encoded_size / 4096; j <= (encoded_size + n - 1) / 4096; ++j)
                if (references[j].fetch_add(1, std::memory_order_relaxed) == 0 && j < old_pages)
                    freed_encoded.fetch_sub(1, std::memory_order_relaxed);
            live_encoded.fetch_add(n, std::memory_order_relaxed);
            encoded_size += n;
            ++encoded_pages;
            ++result.added;
            page.state.store(1, std::memory_order_release);
            void* replaced =
                mmap(arena + i * 4096, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
            if (replaced != arena + i * 4096)
                failed();
            if (budget_ns && std::chrono::duration_cast<std::chrono::nanoseconds>(
                                 std::chrono::steady_clock::now() - started)
                                     .count() >= budget_ns)
                break;
        }
        packing.store(false, std::memory_order_release);
    }
    result.pause_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    return valid;
}
static size_t concurrent_cursor;
static bool repack_concurrent(size_t limit, uint64_t budget_ns, RepackStep& result) {
    PackerGuard guard;
    if (!active.load(std::memory_order_acquire) || !limit)
        return false;
    const auto started = std::chrono::steady_clock::now();
    packing.store(true, std::memory_order_release);
    while (decoders.load(std::memory_order_acquire))
        syscall(SYS_sched_yield);
    bool valid = refresh_locked();
    if (valid) {
        if (options.cold_upgrade)
            upgrade_cold_step_locked(budget_ns ? std::min<uint64_t>(budget_ns / 3, 1000000) : 1000000, 32);
        if (options.compact_fragmentation && fragmentation_bytes() > 4 * 1024 * 1024) {
            encoded_pages = compact_locked();
            restored.store(0, std::memory_order_relaxed);
            result.compacted = true;
        }
    }
    alignas(8) char compressed[4096 + 64], verified[4096];
    while (valid && result.scanned < count && result.added < limit) {
        if (result.scanned && budget_ns &&
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started)
                    .count() >= budget_ns)
            break;
        const size_t index = concurrent_cursor;
        concurrent_cursor = (concurrent_cursor + 1) % count;
        ++result.scanned;
        auto& page = pages[index];
        if (page.state.load(std::memory_order_acquire) == 1 || page.retained)
            continue;
        auto source = arena + index * 4096;
        if (mprotect(source, 4096, PROT_READ)) {
            valid = false;
            break;
        }
        const int n = MetadataPageCodec::compress(source, compressed, sizeof compressed, true);
        valid = n > 0 && MetadataPageCodec::decode(compressed, n, verified, false) == 4096 &&
                !std::memcmp(source, verified, 4096);
        if (!valid || n >= 4096) {
            if (mprotect(source, 4096, PROT_READ | PROT_WRITE))
                failed();
            continue;
        }
        if (encoded_size + size_t(n) > count * 4096 ||
            (options.compact_fragmentation && fragmentation_bytes() > 4 * 1024 * 1024)) {
            encoded_pages = compact_locked();
            restored.store(0, std::memory_order_relaxed);
            result.compacted = true;
        }
        if (encoded_size + size_t(n) > count * 4096) {
            if (mprotect(source, 4096, PROT_READ | PROT_WRITE))
                failed();
            valid = false;
            break;
        }
        const size_t old_pages = (encoded_size + 4095) / 4096;
        page.offset = static_cast<unsigned>(encoded_size);
        page.length = static_cast<unsigned short>(n);
        page.codec = 0;
        ++page.version;
        page.emulated_reads = 0;
        std::memcpy(encoded + encoded_size, compressed, n);
        for (size_t j = encoded_size / 4096; j <= (encoded_size + n - 1) / 4096; ++j)
            if (references[j].fetch_add(1, std::memory_order_relaxed) == 0 && j < old_pages)
                freed_encoded.fetch_sub(1, std::memory_order_relaxed);
        live_encoded.fetch_add(n, std::memory_order_relaxed);
        encoded_size += n;
        ++encoded_pages;
        ++result.added;
        page.state.store(1, std::memory_order_release);
        if (mmap(source, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != source)
            failed();
    }
    packing.store(false, std::memory_order_release);
    result.pause_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    return valid;
}
}

namespace MetadataCompressedCache {
// Decoded copies live in anonymous mappings: Boehm scans the module's .bss as a root.
inline constexpr size_t word_slots = 1024, word_entries = 32768;
static std::atomic<uint64_t> word_reads{0}, word_decodes{0};
struct WordTag {
    size_t page = 0;
    uint64_t version = 0;
};
// Liveness walks read a few words of thousands of pages; single words outlive the page slots.
// Entries are read without the packer lock; the sequence is odd while one is rewritten.
struct WordEntry {
    std::atomic<uint64_t> sequence, address, version, value;
};
static WordTag word_tags[word_slots];
static char* word_bytes;
static std::atomic<WordEntry*> words{nullptr};
static bool words_used;
static WordEntry& word_entry(WordEntry* table, uintptr_t address) {
    return table[(address >> 3) * 0x9E3779B97F4A7C15ULL >> (64 - __builtin_ctzll(word_entries))];
}
// Page versions only grow, so a version read after state 1 was compressed at that version.
static bool cached_word(const WordEntry& entry, uintptr_t address, const Page& page, uint64_t& value) {
    const auto sequence = entry.sequence.load(std::memory_order_acquire);
    if ((sequence & 1) || entry.address.load(std::memory_order_relaxed) != address)
        return false;
    const auto version = entry.version.load(std::memory_order_relaxed),
               cached = entry.value.load(std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_acquire);
    if (entry.sequence.load(std::memory_order_relaxed) != sequence ||
        __atomic_load_n(&page.version, __ATOMIC_ACQUIRE) != version)
        return false;
    value = cached;
    word_reads.fetch_add(1, std::memory_order_relaxed);
    return true;
}
static void clear_cached_words() {
    PackerGuard lock;
    if (!words_used)
        return;
    std::memset(word_tags, 0, sizeof word_tags);
    if (madvise(word_bytes, word_slots * 4096, MADV_DONTNEED))
        failed();
    words_used = false;
}
static bool read_cached_word(uintptr_t address, uint64_t& value) {
    if (!active.load(std::memory_order_acquire))
        return false;
    const auto begin = uintptr_t(arena);
    if (address < begin || address - begin >= count.load(std::memory_order_acquire) * 4096 ||
        (address & 4095) > 4088 || pages[(address - begin) / 4096].state.load(std::memory_order_acquire) != 1)
        return false;
    if (auto* table = words.load(std::memory_order_acquire);
        table && cached_word(word_entry(table, address), address, pages[(address - begin) / 4096], value))
        return true;
    PackerGuard lock;
    if (!word_bytes) {
        void* bytes = mmap(nullptr, word_slots * 4096 + word_entries * sizeof(WordEntry), PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (bytes == MAP_FAILED)
            return false;
        word_bytes = static_cast<char*>(bytes);
        words.store(reinterpret_cast<WordEntry*>(word_bytes + word_slots * 4096), std::memory_order_release);
    }
    packing.store(true, std::memory_order_release);
    while (decoders.load(std::memory_order_acquire))
        syscall(SYS_sched_yield);
    bool read = false;
    const auto index = (address - begin) / 4096;
    const auto& page = pages[index];
    if (page.state.load(std::memory_order_acquire) == 1) {
        auto& entry = word_entry(words.load(std::memory_order_relaxed), address);
        if (cached_word(entry, address, page, value)) {
            packing.store(false, std::memory_order_release);
            return true;
        }
        auto& tag = word_tags[index % word_slots];
        char* decoded = word_bytes + index % word_slots * 4096;
        if (tag.page != index + 1 || tag.version != page.version) {
            if (MetadataPageCodec::decode(encoded + page.offset, page.length, decoded, page.codec) != 4096)
                failed();
            tag = {index + 1, page.version};
            words_used = true;
            word_decodes.fetch_add(1, std::memory_order_relaxed);
        }
        std::memcpy(&value, decoded + (address & 4095), sizeof value);
        const auto sequence = entry.sequence.load(std::memory_order_relaxed);
        entry.sequence.store(sequence + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        entry.address.store(address, std::memory_order_relaxed);
        entry.version.store(page.version, std::memory_order_relaxed);
        entry.value.store(value, std::memory_order_relaxed);
        entry.sequence.store(sequence + 2, std::memory_order_release);
        word_reads.fetch_add(1, std::memory_order_relaxed);
        read = true;
    }
    packing.store(false, std::memory_order_release);
    return read;
}
}
