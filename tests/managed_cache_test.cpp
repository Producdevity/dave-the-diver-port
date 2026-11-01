#ifdef NDEBUG
#error assertions_required
#endif
#include "../src/runtime/memory/managed_codec.h"
#include "../src/runtime/compressed_pages.h"
#include "../src/runtime/memory/metadata_cache.h"
#include "../src/runtime/memory/collector_reads.h"
#include "../src/runtime/memory/discard_free.h"
#include <cassert>
#include <cstdio>
#include <thread>
#include <vector>
#include <atomic>
extern "C" void* page_codec_test_malloc(size_t) {
    std::abort();
}
extern "C" void* page_codec_test_calloc(size_t, size_t) {
    std::abort();
}
extern "C" void* page_codec_test_realloc(void*, size_t) {
    std::abort();
}
struct CountedCodec : ManagedPageCodec {
    inline static std::atomic<uint64_t> decoded{0};
    static int decode(const char* a, char* b, int n, int c, unsigned char codec) {
        ++decoded;
        return ManagedPageCodec::decode(a, b, n, c, codec);
    }
};
using Store = CompressedPages::Store<CountedCodec, CompressedPages::NoRestoreScope, 16384>;
using Collector = ReadThroughCollector<Store>;
static unsigned callbacks;
static size_t original_restore() {
    assert(!Collector::allowed());
    return 0;
}
static void previous(unsigned) {
    assert(!Collector::allowed());
    ++callbacks;
}
static bool eligible(uintptr_t) {
    return Collector::allowed();
}
static uint64_t expected(size_t page, size_t word) {
    return (uint64_t(page + 1) << 32) | (word % 251);
}
template<class Cache> static void check_payload_accounting() {
    std::vector<unsigned> references(Cache::page_limit);
    typename Cache::Guard lock;
    size_t encoded = 0, occupied = 0;
    for (size_t i = 0; i < Cache::count; ++i) {
        const auto& page = Cache::pages[i];
        if (page.state.load() != 1)
            continue;
        assert(page.length && page.offset + size_t(page.length) <= Cache::used);
        encoded += page.length;
        for (size_t j = page.offset / 4096; j <= (page.offset + page.length - 1) / 4096; ++j)
            ++references[j];
    }
    for (size_t i = 0; i < Cache::page_limit; ++i) {
        assert(Cache::references[i] == references[i]);
        occupied += references[i] != 0;
    }
    assert(Cache::live_encoded == encoded && Cache::payload_pages == occupied);
    assert(Cache::fragmentation_bytes_locked() == occupied * 4096 - ((encoded + 4095) & ~size_t(4095)));
}

void managed_fixture() {
    assert(ColdManagedCodec::initialize());
    constexpr size_t count = 8192;
    auto* data = static_cast<uint64_t*>(
        mmap(nullptr, count * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(data != MAP_FAILED);
    std::vector<uintptr_t> addresses;
    for (size_t i = 0; i < count; ++i) {
        addresses.push_back(uintptr_t(data + i * 512));
        for (size_t j = 0; j < 512; ++j)
            data[i * 512 + j] = expected(i, j);
    }
    assert(Store::install(addresses.data(), count, eligible));
    Collector::configure(previous, original_restore);
    for (size_t i = 0; i < count; ++i) {
        assert(Store::compress(i));
        assert(Store::pages[i].codec == 0);
    }
    check_payload_accounting<Store>();
    const auto original = Store::saving();
    uint64_t first = data[0];
    assert(first == expected(0, 0));
    assert(Store::pages[0].restored_ns);
    assert(!Store::compress(0, 5000000000ULL));
    assert(Store::compress(0));
    assert(Store::pages[0].codec == 0);
    assert(!Store::upgrade_cold(0, 5000000000ULL));
    for (size_t i = 1; i < count; ++i) {
        assert(Store::upgrade_cold(i, 5000000000ULL));
        assert(Store::pages[i].codec == 1);
    }
    {
        Store::Guard lock;
        Store::compact_locked();
    }
    check_payload_accounting<Store>();
    const auto strong = Store::saving();
    assert(strong > original + ColdManagedCodec::workspace_bytes + 1024 * 1024);
    assert(Store::upgraded_pages == count - 1);
    std::vector<uint64_t> samples(32 * 512);
    for (size_t k = 0; k < 32; ++k)
        for (size_t j = 0; j < 512; ++j)
            samples[k * 512 + j] = expected(k * (count / 32), j);
    const auto* sample_bytes = reinterpret_cast<const char*>(samples.data());
    assert(!ColdManagedCodec::prepare_dictionary(sample_bytes, 4095));
    assert(ColdManagedCodec::prepare_dictionary(sample_bytes, samples.size() * sizeof(uint64_t)));
    assert(!ColdManagedCodec::prepare_dictionary(sample_bytes, samples.size() * sizeof(uint64_t)));
    assert(ManagedPageCodec::strongest() == 2);
    for (size_t i = 1; i < count; ++i)
        assert(!Store::upgrade_cold(i, 5000000000ULL));
    Store::reset_cold_checks();
    size_t dictionary_pages = 0;
    for (size_t i = 1; i < count; ++i)
        if (Store::upgrade_cold(i, 5000000000ULL)) {
            assert(Store::pages[i].codec == 2);
            ++dictionary_pages;
        }
    {
        Store::Guard lock;
        Store::compact_locked();
    }
    check_payload_accounting<Store>();
    const auto dictionary_saving = Store::saving();
    assert(dictionary_pages > count / 2 && dictionary_saving > strong);
    std::printf("Cold dictionary: upgraded=%zu saving_kib=%zd->%zd\n", dictionary_pages, strong / 1024,
                dictionary_saving / 1024);
    auto faults = Store::fault_restores.load();
    Collector::event(0);
    Collector::event(6);
    for (size_t i = 0; i < count; ++i)
        for (size_t j = 0; j < 512; ++j) {
            auto word = Collector::read_word(uintptr_t(data + i * 512 + j));
            assert(word == expected(i, j));
        }
    assert(Store::fault_restores == faults);
    auto decode_before = CountedCodec::decoded.load();
    auto t = std::chrono::steady_clock::now();
    for (unsigned round = 0; round < 512; ++round)
        for (size_t i = 1; i <= 32; ++i)
            assert(Collector::read_word(uintptr_t(data + i * 512)) == expected(i, 0));
    auto decode_count = CountedCodec::decoded.load() - decode_before;
    auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    std::printf("Interleaved descriptors: cache_slots=%zu reads=16384 decodes=%llu elapsed_ms=%.3f\n",
                sizeof(Store::decoded_pages) / sizeof(Store::decoded_pages[0]),
                (unsigned long long)decode_count, ms);
    const size_t slots = sizeof(Store::decoded_pages) / sizeof(Store::decoded_pages[0]);
    if (slots >= count)
        assert(decode_count == 0);
    else if (slots >= 32)
        assert(decode_count == 32);
    else
        assert(decode_count == 16384);
    Collector::event(4);
    assert(callbacks == 3 && Collector::allowed());
    Collector::release_retained();
    for (const auto& entry : Store::decoded_pages) {
        assert(!entry.address);
        for (char byte : entry.bytes)
            assert(byte == 0);
    }
    const auto clear_started = std::chrono::steady_clock::now();
    auto clear_decodes = CountedCodec::decoded.load();
    for (unsigned i = 0; i < 1024; ++i) {
        uint64_t word = 0;
        assert(Store::read_cached_word(uintptr_t(data + 512), word) && word == expected(1, 0));
        assert(Store::decoded_populated == 1);
        Store::clear_cached_words();
        assert(Store::decoded_populated == 0);
    }
    assert(CountedCodec::decoded - clear_decodes == 1024);
    for (const auto& entry : Store::decoded_pages) {
        assert(!entry.address);
        for (char byte : entry.bytes)
            assert(byte == 0);
    }
    std::printf(
        "Single-page liveness clearing: 1024 reads/decodes, one populated slot per clear, all pointer slots "
        "zero, elapsed_ms=%.3f\n",
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - clear_started).count());
    std::atomic<bool> done{false};
    std::atomic<size_t> packed{0};
    std::thread packer([&] {
        while (!done.load()) {
            for (size_t i = 0; i < count; ++i) {
                packed += Store::compress(i, 1000000ULL);
                Store::upgrade_cold(i, 1000000ULL);
            }
            std::this_thread::yield();
        }
    });
    std::vector<std::thread> writers;
    for (size_t k = 0; k < 4; ++k)
        writers.emplace_back([&, k] {
            for (unsigned r = 0; r < 4; ++r)
                for (size_t i = k; i < count; i += 4)
                    for (size_t j = 0; j < 512; ++j)
                        __atomic_fetch_add(data + i * 512 + j, 1, __ATOMIC_SEQ_CST);
        });
    for (auto& writer : writers)
        writer.join();
    done = true;
    packer.join();
    for (size_t i = 0; i < count; ++i)
        for (size_t j = 0; j < 512; ++j)
            assert(data[i * 512 + j] == expected(i, j) + 4);
    // Freshly accessed pages return to LZ4 rather than immediately repacking with Zstd.
    assert(Store::compress(0));
    assert(Store::pages[0].codec == 0);
    auto* extra = static_cast<uint64_t*>(
        mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(extra != MAP_FAILED);
    for (size_t j = 0; j < 512; ++j)
        extra[j] = expected(3000, j);
    assert(Store::compress(1));
    assert(Store::upgrade_cold(1, 1) == true);
    addresses.push_back(uintptr_t(extra));
    std::sort(addresses.begin(), addresses.end());
    size_t added = 0;
    assert(Store::extend(addresses.data(), addresses.size(), added) && added == 1);
    assert(data[512] == expected(1, 0) + 4);
    const auto extra_index = Store::lower(uintptr_t(extra));
    assert(Store::compress(extra_index, 1));
    assert(Store::pages[extra_index].codec == 2);
    assert(Store::memory_operation(SYS_mprotect, extra, 4096, PROT_READ) == 0);
    for (size_t j = 0; j < 512; ++j)
        assert(extra[j] == expected(3000, j));
    assert(Store::memory_operation(SYS_munmap, extra, 4096) == 0 &&
           Store::pages[extra_index].protection == 0);
    const size_t n = 4096;
    auto result = Store::memory_operation(SYS_madvise, data, n, MADV_DONTNEED);
    assert(result == 0 && Store::pages[0].state == 0);
    for (size_t j = 0; j < 512; ++j)
        assert(data[j] == 0);
    std::printf(
        "PASS 32 MiB mixed cache: fast_saving_kib=%zd cold_saving_kib=%zd extra_kib=%zd net_extra_kib=%zd "
        "upgrades=%llu saved_payload_kib=%llu workspace_kib=%zu; exact collector reads, four writers, "
        "repacking, cooldown, extend, mprotect, munmap and discard; worker_packed=%zu\n",
        original / 1024, strong / 1024, (strong - original) / 1024,
        (strong - original - ssize_t(ColdManagedCodec::workspace_bytes)) / 1024,
        (unsigned long long)Store::upgraded_pages.load(),
        (unsigned long long)Store::upgraded_bytes.load() / 1024, ColdManagedCodec::workspace_bytes / 1024,
        packed.load());
}

#include "../src/runtime/memory/heap_growth.h"
using Growth = HeapGrowth<Store>;
static void add_pages(void* start, size_t n) {
    std::vector<uintptr_t> addresses;
    for (size_t i = 0; i < Store::count; ++i)
        addresses.push_back(Store::pages[i].address);
    for (size_t i = 0; i < n; ++i)
        addresses.push_back(uintptr_t(start) + i * 4096);
    std::sort(addresses.begin(), addresses.end());
    addresses.erase(std::unique(addresses.begin(), addresses.end()), addresses.end());
    auto expected_count = addresses.size() - Store::count;
    size_t added = 0;
    assert(Store::extend(addresses.data(), addresses.size(), added) && added == expected_count);
}
static void write_test() {
    constexpr size_t n = 128;
    auto* data = reinterpret_cast<uint64_t*>(Store::memory_operation(
        SYS_mmap, nullptr, n * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(data != MAP_FAILED);
    for (size_t i = 0; i < n; ++i)
        for (size_t j = 0; j < 512; ++j)
            data[i * 512 + j] = expected(i, j);
    add_pages(data, n);
    for (size_t i = 0; i < n; ++i) {
        auto index = Store::lower(uintptr_t(data + i * 512));
        assert(Store::compress(index));
        if (i & 1)
            assert(Store::upgrade_cold(index, 1));
    }
    auto faults = Store::fault_restores.load();
    Store::clear_cached_words();
    for (size_t i = 1; i <= 32; ++i) {
        uint64_t value;
        assert(Store::read_cached_word(uintptr_t(data + i * 512), value) && value == expected(i, 0));
    }
    for (unsigned round = 1; round <= 128; ++round) {
        assert(Store::write_cached_word(uintptr_t(data), expected(0, 0) + round * 2));
        uint64_t changed;
        assert(Store::read_cached_word(uintptr_t(data), changed) && changed == expected(0, 0) + round * 2);
        const auto decodes = CountedCodec::decoded.load();
        for (size_t i = 1; i <= 32; ++i) {
            uint64_t value;
            assert(Store::read_cached_word(uintptr_t(data + i * 512), value) && value == expected(i, 0));
        }
        assert(CountedCodec::decoded == decodes);
    }
    assert(Store::write_cached_word(uintptr_t(data), expected(0, 0)));
    puts("PASS unrelated page writes preserve 32 decoded pages across 4096 reads");
    for (unsigned round = 0; round < 4; ++round)
        for (size_t i = 0; i < n; ++i) {
            uint64_t value;
            for (size_t j : {size_t(0), size_t(1), size_t(511)}) {
                auto address = uintptr_t(data + i * 512 + j);
                assert(Store::read_cached_word(address, value) && value == expected(i, j) + round);
                assert(Store::write_cached_word(address, value + 1));
                assert(Store::read_cached_word(address, value) && value == expected(i, j) + round + 1);
                assert(Store::write_cached_word(address, value));
            }
            assert(!Store::write_cached_word(uintptr_t(data + i * 512) + 1, 0));
        }
    const auto used_before_tags = Store::used;
    const auto encoded_before_tags = Store::encoded_word_writes.load();
    const auto tags_start = std::chrono::steady_clock::now();
    for (size_t i = 0; i < n; ++i) {
        uint64_t value;
        assert(Store::read_cached_word(uintptr_t(data + i * 512), value));
        auto decodes = CountedCodec::decoded.load();
        for (size_t j = 0; j < 512; ++j) {
            auto address = uintptr_t(data + i * 512 + j);
            assert(Store::read_cached_word(address, value));
            assert(Store::write_cached_word(address, value ^ 1));
            assert(Store::read_cached_word(address, value));
            assert(Store::write_cached_word(address, value ^ 1));
        }
        assert(CountedCodec::decoded == decodes);
    }
    assert(Store::used == used_before_tags && Store::encoded_word_writes == encoded_before_tags &&
           Store::tagged_word_writes >= n * 1024);
    printf("PASS 131072 liveness tag toggles: no codec calls, no payload growth, elapsed_ms=%.3f\n",
           std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tags_start).count());
    assert(Store::write_cached_word(uintptr_t(data), expected(0, 0) + 4 + 1));
    auto* inserted = reinterpret_cast<uint64_t*>(Store::memory_operation(
        SYS_mmap, nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(inserted != MAP_FAILED);
    inserted[0] = 9;
    add_pages(inserted, 1);
    uint64_t tagged;
    assert(Store::read_cached_word(uintptr_t(data), tagged) && tagged == expected(0, 0) + 5);
    Store::clear_cached_words();
    assert(Store::read_cached_word(uintptr_t(data), tagged) && tagged == expected(0, 0) + 5);
    assert(Store::write_cached_word(uintptr_t(data), expected(0, 0) + 4));
    assert(Store::memory_operation(SYS_munmap, inserted, 4096) == 0);
    assert(Store::fault_restores == faults);
    {
        Store::Guard lock;
        Store::compact_locked();
    }
    for (size_t i = 0; i < n; ++i)
        for (size_t j = 0; j < 512; ++j)
            assert(data[i * 512 + j] == expected(i, j) + ((j == 0 || j == 1 || j == 511) ? 4 : 0));
    auto index = Store::lower(uintptr_t(data));
    assert(Store::compress(index));
    Store::deferred_protection = true;
    assert(!Store::memory_operation(SYS_mprotect, data, 4096, PROT_READ));
    assert(!Store::write_cached_word(uintptr_t(data), 0));
    assert(!Store::memory_operation(SYS_mprotect, data, 4096, PROT_READ | PROT_WRITE));
    assert(Store::write_cached_word(uintptr_t(data), 31));
    assert(Store::memory_operation(SYS_madvise, data, 4096, MADV_DONTNEED) == 0);
    assert(!Store::write_cached_word(uintptr_t(data), 12) && data[0] == 0);
    assert(Store::memory_operation(SYS_munmap, data, n * 4096) == 0);
    assert(!Store::write_cached_word(uintptr_t(data), 12));
    Store::clear_cached_words();
    for (auto& e : Store::decoded_pages) {
        assert(!e.address);
        for (char b : e.bytes)
            assert(!b);
    }
    puts("PASS compressed LZ4/Zstd word mutations: exact neighboring bytes, generation invalidation, no-op, "
         "unaligned/read-only/unmapped rejection, compaction and mapping lifecycle");
}
static void growth_test() {
    assert(Growth::initialize());
    assert(!Growth::observe(0, 4096) && !Growth::observe(1, 4096) && !Growth::observe(4096, 0) &&
           !Growth::observe(4096, 3) && !Growth::observe(UINTPTR_MAX - 4095, 8192));
    constexpr size_t pages = 4096;
    auto* data = reinterpret_cast<uint64_t*>(Store::memory_operation(
        SYS_mmap, nullptr, pages * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(data != MAP_FAILED);
    assert(Growth::observe(uintptr_t(data), pages * 4096));
    assert(!Growth::idle());
    std::atomic<bool> written{false};
    std::thread worker([&] {
        while (!Growth::idle()) {
            Growth::poll(128, 3000000);
            timespec pause{0, 20000000};
            nanosleep(&pause, nullptr);
        }
    });
    timespec before{0, 40000000};
    nanosleep(&before, nullptr);
    for (size_t i = 0; i < pages; ++i)
        for (size_t j = 0; j < 512; ++j)
            data[i * 512 + j] = expected(i + 2000, j);
    written = true;
    worker.join();
    assert(Growth::idle() && Growth::registered > 0 && Growth::compressed > 0);
    auto saving = Store::saving();
    size_t cold = 0;
    for (size_t i = 0; i < pages; ++i) {
        auto n = Store::lower(uintptr_t(data) + i * 4096);
        cold += Store::pages[n].state == 1;
    }
    assert(cold == pages);
    for (size_t i = 0; i < pages; ++i)
        for (size_t j = 0; j < 512; ++j)
            assert(data[i * 512 + j] == expected(i + 2000, j));
    for (unsigned i = 0; i < 64; ++i)
        assert(Growth::observe(uintptr_t(data), 4096));
    assert(!Growth::observe(uintptr_t(data), 4096));
    while (!Growth::idle())
        Growth::poll(128, 3000000);
    assert(Growth::produced == Growth::consumed);
    assert(Store::memory_operation(SYS_munmap, data, pages * 4096) == 0);
    printf("PASS native-notified 16 MiB growth without frame callbacks: registered=%llu compressed=%llu "
           "retained_cold=%zu saving_kib=%zd; delayed writes, concurrent scans, bounded priority sweeps, "
           "duplicate registration and full queue\n",
           (unsigned long long)Growth::registered.load(), (unsigned long long)Growth::compressed.load(), cold,
           saving / 1024);
}
static void range_miss_test() {
    uint64_t output = 0xabcdef;
    const uintptr_t misses[] = {0, Store::first_address.load() - 4096, Store::last_address.load() + 4096,
                                UINTPTR_MAX - 4095};
    for (auto at : misses)
        assert(!Store::read_cached_word(at, output) && output == 0xabcdef);
    constexpr unsigned n = 250000;
    unsigned found = 0;
    auto start = Store::monotonic_ns();
    for (unsigned i = 0; i < n; ++i) {
        Store::Guard lock;
        auto at = Store::lower(0);
        found += at < Store::count && Store::pages[at].address == 0;
    }
    const auto original = Store::monotonic_ns() - start;
    start = Store::monotonic_ns();
    for (unsigned i = 0; i < n; ++i)
        found += Store::read_cached_word(0, output);
    const auto current = Store::monotonic_ns() - start;
    assert(!found && output == 0xabcdef);
    printf("PASS negative managed-range checks: original_guard_ns=%llu fast_reject_ns=%llu reads=%u\n",
           (unsigned long long)original, (unsigned long long)current, n);
}

static void discard_free_extent() {
    using FreeStore = CompressedPages::Store<CountedCodec, CompressedPages::NoRestoreScope, 64>;
    using Discard = ManagedHeap::DiscardFree<FreeStore>;
    auto* data = static_cast<char*>(mmap(nullptr, 5 * 4096, PROT_READ | PROT_WRITE,
                                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(data != MAP_FAILED);
    for (unsigned i = 0; i < 5; ++i)
        std::memset(data + i * 4096, 0x20 + i, 4096);
    const uintptr_t addresses[] = {uintptr_t(data + 4096), uintptr_t(data + 8192)};
    assert(FreeStore::install(addresses, 2, eligible));
    assert(FreeStore::compress(0));
    assert(FreeStore::write_cached_word(addresses[0] + 24, 0x2121212121212120ULL));
    const auto decoded = CountedCodec::decoded.load();
    assert(Discard::prepare(uintptr_t(data + 4097), 4094));
    assert(FreeStore::pages[0].state.load() == 1 && CountedCodec::decoded.load() == decoded);
    assert(Discard::prepare(uintptr_t(data + 4096), 3 * 4096));
    assert(FreeStore::pages[0].state.load() == 0 && CountedCodec::decoded.load() == decoded);
    assert(!FreeStore::memory_operation(SYS_madvise, data + 4096, 3 * 4096, MADV_DONTNEED));
    assert(CountedCodec::decoded.load() == decoded && !FreeStore::fault_restores.load());
    for (size_t i = 4096; i < 4 * 4096; ++i)
        assert(!data[i]);
    for (size_t i = 0; i < 4096; ++i)
        assert(data[i] == 0x20 && data[4 * 4096 + i] == 0x24);
    assert(!FreeStore::compressed_hints.possible(addresses[0]));
    uint64_t value = 0xabcdef;
    assert(!FreeStore::read_cached_word(addresses[0] + 24, value) && value == 0xabcdef);
    for (unsigned i = 0; i < 8; ++i) {
        std::memset(data + 4096, 0x55, 4096);
        assert(FreeStore::compress(0));
        assert(FreeStore::read_cached_word(addresses[0] + 24, value) && value == 0x5555555555555555ULL);
        const auto before = CountedCodec::decoded.load();
        assert(Discard::prepare(addresses[0], 3 * 4096));
        assert(!FreeStore::memory_operation(SYS_madvise, data + 4096, 3 * 4096, MADV_DONTNEED));
        assert(CountedCodec::decoded.load() == before && !data[4096]);
    }
    assert(!Discard::prepare(UINTPTR_MAX - 1, 4096));
    assert(!FreeStore::memory_operation(SYS_munmap, data, 5 * 4096));
    std::puts("PASS free extent discard: mixed cached/resident/untracked pages, zero decompressions, live boundaries and reuse");
}

static void packing_threshold() {
    using Cache = CompressedPages::Store<CountedCodec, CompressedPages::NoRestoreScope, 512>;
    constexpr size_t count = 256, bytes = count * 4096;
    auto data = static_cast<unsigned char*>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE,
                                                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(data != MAP_FAILED);
    std::vector<unsigned char> original(bytes);
    uintptr_t addresses[count];
    for (size_t i = 0; i < count; ++i) {
        addresses[i] = uintptr_t(data + i * 4096);
        uint32_t random = 0x5a13d721u + i;
        for (size_t j = 0; j < 1024; ++j) {
            random ^= random << 13; random ^= random >> 17; random ^= random << 5;
            original[i * 4096 + j] = random;
        }
        for (size_t j = 1024; j < 4096; ++j)
            original[i * 4096 + j] = original[i * 4096 + j % 1024];
    }
    std::memcpy(data, original.data(), bytes);
    assert(Cache::install(addresses, count, eligible));
    for (size_t i = 0; i < count; ++i)
        assert(Cache::compress(i));
    const uint64_t changed = 0xf9317ace0048d1b2ULL;
    assert(Cache::write_cached_word(addresses[0], changed));
    std::memcpy(original.data(), &changed, sizeof changed);
    check_payload_accounting<Cache>();
    assert(Cache::write_cached_word(addresses[0], changed ^ 1));
    assert(Cache::write_cached_word(addresses[0], changed));
    check_payload_accounting<Cache>();
    for (size_t i = 1; i < count; i += 2)
        assert(data[i * 4096] == original[i * 4096]);
    check_payload_accounting<Cache>();
    {
        Cache::Guard lock;
        auto fragmentation = Cache::fragmentation_bytes_locked();
        assert(fragmentation > 64 * 1024);
        const auto used = Cache::used;
        assert(!Cache::compact_if_fragmented_locked(fragmentation + 4096) && Cache::used == used);
        assert(Cache::compact_if_fragmented_locked(fragmentation));
        assert(Cache::used == Cache::live_encoded && !Cache::fragmentation_bytes_locked());
    }
    check_payload_accounting<Cache>();
    assert(!std::memcmp(data, original.data(), bytes));
    check_payload_accounting<Cache>();
    {
        Cache::Guard lock;
        const auto used = Cache::used;
        assert(used && !Cache::payload_pages && !Cache::live_encoded);
        assert(!Cache::compact_if_fragmented_locked(1) && Cache::used == used);
    }
    bool reclaimed_offsets = false;
    for (unsigned cycle = 0; cycle < 10; ++cycle) {
        const auto before = Cache::used;
        for (size_t i = 0; i < count; ++i)
            assert(Cache::compress(i));
        reclaimed_offsets |= Cache::used < before;
        check_payload_accounting<Cache>();
        assert(!std::memcmp(data, original.data(), bytes));
        check_payload_accounting<Cache>();
    }
    assert(reclaimed_offsets);
    assert(!Cache::memory_operation(SYS_munmap, data, bytes));
    check_payload_accounting<Cache>();
    std::puts("PASS payload accounting: packing threshold, discarded holes, word mutations and append capacity reuse");
}

int main() {
    managed_fixture();
    write_test();
    growth_test();
    range_miss_test();
    discard_free_extent();
    packing_threshold();
}
