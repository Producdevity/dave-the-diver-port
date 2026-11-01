#include "../src/runtime/memory/metadata_cache.h"
#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <signal.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>
static_assert(sizeof(MetadataCompressedCache::Page) == 32);
static_assert(offsetof(MetadataCompressedCache::Page, version) == 16);
static_assert(offsetof(MetadataCompressedCache::Page, codec) == 1);
static_assert(offsetof(MetadataCompressedCache::Page, offset) == 4);
struct Case {
    bool zstd = false, dictionary = false, growth = false, fragmented = false, mixed = false, compact = false,
         repack = false, step = false, budget = false;
};
static Case scenario;
static char* fixture;
static bool mixed_entropy, fragmented_fixture;
static char expected_byte(size_t page, size_t offset) {
    if ((fragmented_fixture && offset < 2048) || (mixed_entropy && page % 17 == 0)) {
        uint32_t x = uint32_t(page * 4096 + offset);
        x ^= x >> 16;
        x *= 0x85ebca6b;
        x ^= x >> 13;
        x *= 0xc2b2ae35;
        x ^= x >> 16;
        return char(x);
    }
    return char((page + offset % 97) & 255);
}
extern "C" size_t metadata_anonymous_range(void** result) {
    *result = fixture;
    return 128 * 4096;
}
static void check_payload() {
    size_t bytes = 0;
    for (size_t i = 0; i < MetadataCompressedCache::count; ++i)
        if (MetadataCompressedCache::pages[i].state.load() == 1)
            bytes += MetadataCompressedCache::pages[i].length;
    assert(bytes == MetadataCompressedCache::live_encoded.load());
}
static bool stopped;
static void stop() {
    assert(!MetadataCompressedCache::packing.load());
    assert(!MetadataCompressedCache::packer.test_and_set());
    MetadataCompressedCache::packer.clear();
    assert(!stopped);
    stopped = true;
}
static void start() {
    assert(!MetadataCompressedCache::packing.load());
    assert(!MetadataCompressedCache::packer.test_and_set());
    MetadataCompressedCache::packer.clear();
    assert(stopped);
    stopped = false;
}
static void previous(int, siginfo_t*, void*) { _exit(73); }
static std::atomic<size_t> growth_bytes;
static size_t growing_range(void** pointer) {
    *pointer = fixture;
    return growth_bytes.load(std::memory_order_acquire);
}
static void test_growth() {
    const size_t capacity = 512 * 4096, initial = 128 * 4096;
    fixture = static_cast<char*>(mmap(nullptr, capacity, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(fixture != MAP_FAILED);
    for (size_t i = 0; i < initial; ++i)
        fixture[i] = expected_byte(i / 4096, i % 4096);
    growth_bytes.store(initial);
    assert(MetadataCompressedCache::install({scenario.zstd, scenario.dictionary, true, true}, fixture, initial, stop,
                                            start, capacity, growing_range));
    assert(MetadataCompressedCache::count.load() == 128);
    for (size_t i = initial; i < capacity; i += 4096)
        assert(fixture[i] == 0);
    const auto before = MetadataCompressedCache::saving_bytes();
    for (size_t page = 128; page < 384; ++page) {
        for (size_t offset = 0; offset < 4096; ++offset)
            fixture[page * 4096 + offset] = expected_byte(page, offset);
    }
    growth_bytes.store(384 * 4096, std::memory_order_release);
    assert(MetadataCompressedCache::repack(stop, start));
    assert(MetadataCompressedCache::count.load() == 384);
    assert(MetadataCompressedCache::saving_bytes() > before + 128 * 4096);
    for (size_t i = 0; i < 384 * 4096; ++i)
        assert(fixture[i] == expected_byte(i / 4096, i % 4096));
    for (size_t page = 384; page < 512; ++page) {
        for (size_t offset = 0; offset < 4096; ++offset)
            fixture[page * 4096 + offset] = expected_byte(page, offset);
    }
    growth_bytes.store(capacity, std::memory_order_release);
    std::thread readers[4];
    for (size_t r = 0; r < 4; ++r)
        readers[r] = std::thread([r] {
            for (size_t page = r; page < 512; page += 4)
                assert(fixture[page * 4096 + 97] == expected_byte(page, 97));
        });
    MetadataCompressedCache::RepackStep step;
    assert(MetadataCompressedCache::repack_step(stop, start, 512, 0, step));
    for (auto& reader : readers)
        reader.join();
    assert(MetadataCompressedCache::count.load() == 512);
    for (size_t page = 0; page < 512; ++page) {
        assert(fixture[page * 4096 + 97] == expected_byte(page, 97));
        fixture[page * 4096 + 63] = 42;
    }
    assert(MetadataCompressedCache::repack(stop, start));
    for (size_t page = 0; page < 512; ++page)
        assert(fixture[page * 4096 + 63] == 42);
    growth_bytes.store(capacity + 4096);
    assert(!MetadataCompressedCache::repack(stop, start));
    assert(!stopped);
    check_payload();
    growth_bytes.store(initial);
    assert(!MetadataCompressedCache::repack(stop, start));
    assert(!stopped);
    check_payload();
    growth_bytes.store(capacity);
    assert(MetadataCompressedCache::repack(stop, start));
    std::puts("PASS later metadata allocation, unused reservation exclusion, preserved writes, concurrent reads and "
              "invalid growth rejection");
}
static void run() {
    if (scenario.growth) {
        test_growth();
        return;
    }
    const size_t total_pages = scenario.fragmented ? 8192 : 128;
    assert(total_pages >= 128 && total_pages <= 32768);
    const size_t bytes = total_pages * 4096;
    fixture = static_cast<char*>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(fixture != MAP_FAILED);
    mixed_entropy = scenario.mixed;
    fragmented_fixture = scenario.fragmented;
    for (size_t i = 0; i < bytes; ++i)
        fixture[i] = expected_byte(i / 4096, i % 4096);
    struct sigaction prior{};
    prior.sa_sigaction = previous;
    prior.sa_flags = SA_SIGINFO;
    sigemptyset(&prior.sa_mask);
    assert(!sigaction(SIGSEGV, &prior, nullptr));
    const MetadataCompressedCache::Options configuration{scenario.zstd, scenario.dictionary, true, true};
    assert(!MetadataCompressedCache::install(configuration, fixture + 1, bytes, stop, start));
    assert(!MetadataCompressedCache::install(configuration, fixture, bytes, nullptr, start));
    assert(!MetadataCompressedCache::install(configuration, fixture, bytes, stop, nullptr));
    assert(!MetadataCompressedCache::install(configuration, fixture, 0, stop, start));
    assert(!MetadataCompressedCache::active.load() && !stopped);
    for (size_t i = 0; i < bytes; ++i)
        assert(fixture[i] == expected_byte(i / 4096, i % 4096));
    const bool compacting = scenario.compact || fragmented_fixture;
    std::atomic<bool> reading{!compacting && !scenario.budget};
    std::thread readers[4];
    for (auto& reader : readers)
        reader = std::thread([&] {
            while (reading.load()) {
                for (size_t page = 0; page < total_pages; ++page)
                    assert(fixture[page * 4096 + 4095] == expected_byte(page, 4095));
            }
        });
    assert(MetadataCompressedCache::install({scenario.zstd, scenario.dictionary, true, true}, fixture, bytes, stop,
                                            start));
    reading.store(false);
    for (auto& reader : readers)
        reader.join();
    assert(!MetadataCompressedCache::install({!scenario.zstd, false, false, false}, fixture, bytes, stop, start));
    assert(MetadataCompressedCache::options.zstd == configuration.zstd);
    assert(MetadataCompressedCache::options.dictionary == configuration.dictionary);
    assert(MetadataCompressedCache::options.cold_upgrade && MetadataCompressedCache::options.compact_fragmentation);
    assert(!stopped);
    check_payload();
    if (fragmented_fixture) {
        for (size_t page = 0; page < total_pages; page += 2)
            assert(fixture[page * 4096 + 97] == expected_byte(page, 97));
        check_payload();
        const auto before = MetadataCompressedCache::storage_bytes();
        assert(MetadataCompressedCache::fragmentation_bytes() > 4 * 1024 * 1024);
        MetadataCompressedCache::RepackStep result;
        assert(MetadataCompressedCache::repack_step(stop, start, 1, 3000000, result));
        check_payload();
        assert(result.compacted && before > MetadataCompressedCache::storage_bytes() + 4 * 1024 * 1024);
        std::printf("PASS pressure compaction reclaimed=%zu live_payload=%zu pause_ms=%.3f\n",
                    before - MetadataCompressedCache::storage_bytes(), MetadataCompressedCache::live_encoded.load(),
                    result.pause_ms);
    }
    if (scenario.budget) {
        size_t cold = 0;
        while (cold < total_pages && MetadataCompressedCache::pages[cold].state.load() != 1)
            ++cold;
        assert(cold < total_pages);
        MetadataCompressedCache::step_cursor = cold;
        MetadataCompressedCache::RepackStep skipped;
        assert(MetadataCompressedCache::repack_step(stop, start, total_pages, 1, skipped));
        assert(!stopped);
        check_payload();
        assert(skipped.scanned == 1 && skipped.added == 0);
        char compressed[4096 + 64];
        size_t warm = 0;
        while (warm < total_pages) {
            if (MetadataCompressedCache::pages[warm].state.load() == 0 &&
                LZ4_compress_default(fixture + warm * 4096, compressed, 4096, sizeof compressed) >= 4096)
                break;
            ++warm;
        }
        assert(warm < total_pages);
        MetadataCompressedCache::step_cursor = warm;
        MetadataCompressedCache::RepackStep entropy;
        assert(MetadataCompressedCache::repack_step(stop, start, total_pages, 1, entropy));
        assert(!stopped);
        check_payload();
        assert(entropy.scanned == 1 && entropy.added == 0);
        std::puts("PASS time budget bounds cold and incompressible page scans");
    }
    if (compacting) {
        for (size_t page = 0; page < total_pages; page += 2) {
            assert(fixture[page * 4096 + 64] == expected_byte(page, 64));
            fixture[page * 4096 + 63] = 42;
        }
        auto before = MetadataCompressedCache::storage_bytes();
        assert(MetadataCompressedCache::compact(stop, start));
        assert(MetadataCompressedCache::storage_bytes() <= before);
        for (size_t page = 0; page < total_pages; page += 2)
            assert(fixture[page * 4096 + 63] == 42);
        std::atomic<bool> go{false};
        std::thread racing[4];
        for (size_t i = 0; i < 4; ++i)
            racing[i] = std::thread([&, i] {
                while (!go.load()) {
                };
                for (size_t page = 1 + i * 4; page < total_pages; page += 16)
                    assert(fixture[page * 4096 + 65] == expected_byte(page, 65));
            });
        go.store(true);
        assert(MetadataCompressedCache::compact(stop, start));
        for (auto& reader : racing)
            reader.join();
        assert(MetadataCompressedCache::compact(stop, start));
        assert(!stopped);
        check_payload();
    }
    if (scenario.repack) {
        for (size_t round = 0; round < 4; ++round) {
            for (size_t page = round % 3; page < total_pages; page += 3) {
                assert(fixture[page * 4096 + 97] == expected_byte(page, 97));
                fixture[page * 4096 + 63] = char(round + 40);
            }
            std::atomic<bool> go{false};
            std::thread racing[4];
            for (size_t i = 0; i < 4; ++i)
                racing[i] = std::thread([&, i] {
                    while (!go.load()) {
                    };
                    for (size_t page = 1 + i * 4; page < total_pages; page += 16)
                        assert(fixture[page * 4096 + 65] == expected_byte(page, 65));
                });
            go.store(true);
            assert(MetadataCompressedCache::repack(stop, start));
            for (auto& reader : racing)
                reader.join();
            assert(!stopped);
            check_payload();
            assert(MetadataCompressedCache::compact(stop, start));
            assert(MetadataCompressedCache::encoded_size <= bytes);
            for (size_t page = round % 3; page < total_pages; page += 3)
                assert(fixture[page * 4096 + 63] == char(round + 40));
        }
        std::puts("PASS repeated resident recompression, mixed packed order, preserved writes and racing readers");
    }
    if (scenario.step) {
        std::vector<double> pauses;
        size_t compacted = 0;
        for (size_t round = 0; round < 48; ++round) {
            for (size_t page = 0; page < total_pages; ++page) {
                assert(fixture[page * 4096 + 97] == expected_byte(page, 97));
                fixture[page * 4096 + 62] = char(round + 30);
            }
            for (size_t step = 0; step < (total_pages + 63) / 64 + 2; ++step) {
                MetadataCompressedCache::RepackStep result;
                assert(MetadataCompressedCache::repack_step(stop, start, 64, 0, result));
                assert(!stopped);
                check_payload();
                assert(result.added <= 64);
                pauses.push_back(result.pause_ms);
                compacted += result.compacted;
                assert(MetadataCompressedCache::storage_bytes() <= bytes);
            }
            for (size_t page = 0; page < total_pages; ++page)
                assert(fixture[page * 4096 + 62] == char(round + 30));
        }
        assert(compacted > 0);
        std::sort(pauses.begin(), pauses.end());
        std::printf(
            "PASS bounded recompression cycles=48 steps=%zu compactions=%zu p95_ms=%.3f p99_ms=%.3f worst_ms=%.3f\n",
            pauses.size(), compacted, pauses[pauses.size() * 95 / 100], pauses[pauses.size() * 99 / 100],
            pauses.back());
    }
    size_t cold = 0;
    while (cold < total_pages && MetadataCompressedCache::pages[cold].state.load() != 1)
        ++cold;
    if (cold == total_pages) {
        assert(MetadataCompressedCache::repack(stop, start));
        for (cold = 0; cold < total_pages && MetadataCompressedCache::pages[cold].state.load() != 1;)
            ++cold;
    }
    assert(cold < total_pages);
    struct sigaction handler{};
    assert(!sigaction(SIGSEGV, nullptr, &handler) && (handler.sa_flags & SA_SIGINFO));
    siginfo_t info{};
    info.si_signo = SIGSEGV;
    info.si_code = SEGV_MAPERR;
    info.si_addr = fixture + cold * 4096 + 33;
    handler.sa_sigaction(SIGSEGV, &info, nullptr);
    assert(MetadataCompressedCache::pages[cold].state.load() == 0);
    assert(fixture[cold * 4096 + 33] == expected_byte(cold, 33));
    std::thread workers[8];
    for (size_t thread = 0; thread < 8; ++thread)
        workers[thread] = std::thread([thread, total_pages] {
            for (size_t page = 0; page < total_pages; ++page) {
                for (size_t offset = 64; offset < 4096; ++offset)
                    assert(fixture[page * 4096 + offset] == expected_byte(page, offset));
                *reinterpret_cast<size_t*>(fixture + page * 4096 + thread * sizeof(size_t)) = page + thread + 1000;
            }
        });
    for (auto& worker : workers)
        worker.join();
    for (size_t page = 0; page < total_pages; ++page) {
        assert(MetadataCompressedCache::pages[page].state.load() == 0);
        for (size_t thread = 0; thread < 8; ++thread)
            assert(*reinterpret_cast<size_t*>(fixture + page * 4096 + thread * sizeof(size_t)) == page + thread + 1000);
    }
    auto child = fork();
    assert(child >= 0);
    if (!child) {
        raise(SIGSEGV);
        _exit(99);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 73);
    assert(MetadataCompressedCache::restored.load() == MetadataCompressedCache::encoded_pages);
    assert(MetadataCompressedCache::storage_bytes() == 0);
    if (compacting) {
        assert(MetadataCompressedCache::compact(stop, start));
        assert(MetadataCompressedCache::storage_bytes() == 0);
        std::puts("PASS packed storage compaction, preserved writes, racing cold readers and fully restored cache");
    }
    std::puts(
        "PASS compressed cache concurrent reads, byte preservation, writes, packed-page retirement, signal forwarding");
}

extern "C" void* page_codec_test_malloc(size_t) { std::abort(); }
extern "C" void* page_codec_test_calloc(size_t, size_t) { std::abort(); }
extern "C" void* page_codec_test_realloc(void*, size_t) { std::abort(); }

static volatile sig_atomic_t signal_reads;
static void deferred_read(int) {
    assert(!MetadataCompressedCache::packer.test_and_set());
    MetadataCompressedCache::packer.clear();
    ++signal_reads;
}
static void test_signal_lock() {
    struct sigaction action{}, original{};
    action.sa_handler = deferred_read;
    sigemptyset(&action.sa_mask);
    assert(!sigaction(SIGUSR1, &action, &original));
    sigset_t before, after;
    assert(!pthread_sigmask(SIG_SETMASK, nullptr, &before));
    {
        MetadataCompressedCache::PackerGuard guard;
        assert(!raise(SIGUSR1) && signal_reads == 0);
    }
    assert(signal_reads == 1);
    assert(!pthread_sigmask(SIG_SETMASK, nullptr, &after));
    for (int n = 1; n < NSIG; ++n)
        assert(sigismember(&before, n) == sigismember(&after, n));
    assert(!sigaction(SIGUSR1, &original, nullptr));
}

__attribute__((noinline)) static unsigned char metadata_read(volatile unsigned char* memory) {
    return memory[65];
}

static void test_recent_pages() {
    using namespace MetadataCompressedCache;
    constexpr size_t total = 64, budget = 8;
    auto* memory = static_cast<char*>(mmap(nullptr, total * 4096, PROT_READ | PROT_WRITE,
                                          MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(memory != MAP_FAILED);
    for (size_t i = 0; i < total * 4096; ++i)
        memory[i] = expected_byte(i / 4096, i % 4096);
    assert(install({false, false, false, true, budget}, memory, total * 4096, stop, start));
    const auto reader = reinterpret_cast<uintptr_t>(metadata_read);
    assert(MetadataLoadEmulator::initialize(reader, reader + 64));
    MetadataLoadEmulator::enabled.store(true);
    for (size_t i = 0; i < 64; ++i)
        assert(metadata_read(reinterpret_cast<volatile unsigned char*>(memory)) ==
               static_cast<unsigned char>(expected_byte(0, 65)));
    MetadataLoadEmulator::enabled.store(false);
    assert(MetadataLoadEmulator::reads.load() == 16 && restored.load() == 1);
    for (size_t i = 0; i < budget; ++i)
        assert(memory[i * 4096 + 65] == expected_byte(i, 65));
    const auto restores = restored.load();
    for (size_t round = 0; round < 32; ++round) {
        RepackStep result;
        assert(repack_concurrent(total, 0, result));
        assert(result.added == 0);
        for (size_t i = 0; i < budget; ++i) {
            memory[i * 4096 + 63] = char(round);
            assert(memory[i * 4096 + 63] == char(round));
            assert(pages[i].retained && pages[i].state.load() == 0);
        }
    }
    assert(restored.load() == restores && retained_pages == budget);
    assert(memory[budget * 4096 + 65] == expected_byte(budget, 65));
    assert(!pages[0].retained && pages[budget].retained);
    RepackStep displaced;
    assert(repack_concurrent(total, 0, displaced));
    assert(displaced.added == 1 && pages[0].state.load() == 1);
    assert(memory[63] == 31);
    std::thread readers[4];
    for (size_t thread = 0; thread < 4; ++thread)
        readers[thread] = std::thread([&, thread] {
            for (size_t round = 0; round < 8; ++round)
                for (size_t i = thread; i < total; i += 4)
                    assert(memory[i * 4096 + 65] == expected_byte(i, 65));
        });
    for (auto& thread : readers)
        thread.join();
    size_t kept = 0;
    for (size_t i = 0; i < total; ++i)
        kept += pages[i].retained;
    assert(kept == budget && retained_pages == budget);
    assert(repack(stop, start));
    check_payload();
    for (size_t i = 0; i < total; ++i) {
        assert(memory[i * 4096 + 65] == expected_byte(i, 65));
        if (i < budget)
            assert(memory[i * 4096 + 63] == 31);
    }
    std::puts("PASS bounded recent metadata residency, repeated reclamation, eviction, writes and concurrent faults");
}

static uint64_t expected_word(size_t page, size_t offset) {
    uint64_t value = 0;
    for (size_t i = 0; i < 8; ++i)
        value |= uint64_t(static_cast<unsigned char>(expected_byte(page, offset + i))) << (8 * i);
    return value;
}
static void test_cached_words() {
    using namespace MetadataCompressedCache;
    constexpr size_t total = word_slots + 76;
    auto* memory = static_cast<char*>(mmap(nullptr, total * 4096, PROT_READ | PROT_WRITE,
                                          MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(memory != MAP_FAILED);
    for (size_t i = 0; i < total * 4096; ++i)
        memory[i] = expected_byte(i / 4096, i % 4096);
    assert(install({true, false, false, false, 0}, memory, total * 4096, stop, start));
    const auto at = [&](size_t page, size_t offset) { return uintptr_t(memory + page * 4096 + offset); };
    uint64_t value = 0;
    for (size_t round = 0; round < 2; ++round)
        for (size_t i = 0; i < total; ++i) {
            const size_t offset = 8 * (i % 512);
            assert(read_cached_word(at(i, offset), value) && value == expected_word(i, offset));
        }
    // Pages i and i + word_slots share a page slot; the second round finds its words in their entries
    // except for rare entry collisions.
    const auto decodes = word_decodes.load();
    assert(decodes >= total && decodes < total + 16);
    for (size_t i = 76; i < word_slots; ++i)
        assert(read_cached_word(at(i, 16), value) && value == expected_word(i, 16));
    assert(word_decodes.load() == decodes);
    assert(!read_cached_word(at(0, 4093), value));
    assert(!read_cached_word(at(total, 0), value));
    assert(memory[100 * 4096 + 7] == expected_byte(100, 7));
    assert(pages[100].state.load() == 0 && !read_cached_word(at(100, 800), value));
    memory[100 * 4096 + 800] = 0x5a;
    assert(repack(stop, start));
    assert(pages[100].state.load() == 1);
    assert(read_cached_word(at(100, 800), value) && (value & 255) == 0x5a);
    assert(word_decodes.load() == decodes + 1);
    clear_cached_words();
    assert(read_cached_word(at(100, 800), value) && (value & 255) == 0x5a);
    assert(word_decodes.load() == decodes + 1);
    assert(read_cached_word(at(200, 8), value) && value == expected_word(200, 8));
    assert(word_decodes.load() == decodes + 2);
    std::atomic<bool> reading{true};
    std::thread readers[4];
    for (size_t thread = 0; thread < 4; ++thread)
        readers[thread] = std::thread([&, thread] {
            uint64_t word = 0;
            while (reading.load())
                for (size_t i = 300 + thread; i < 500; i += 4) {
                    const size_t offset = 8 * (i % 512);
                    if (read_cached_word(at(i, offset), word))
                        assert(word == expected_word(i, offset));
                }
        });
    for (size_t i = 300; i < 500; ++i)
        assert(memory[i * 4096 + 9] == expected_byte(i, 9));
    reading.store(false);
    for (auto& thread : readers)
        thread.join();
    for (size_t i = 300; i < 500; ++i)
        assert(pages[i].state.load() == 0 && !read_cached_word(at(i, 8 * (i % 512)), value));
    std::puts("PASS metadata cached words across slot collisions, restoration, repacking, clearing and concurrent faults");
}
int main() {
    test_signal_lock();
    const auto words_child = fork();
    assert(words_child >= 0);
    if (!words_child) {
        test_cached_words();
        std::fflush(stdout);
        _exit(0);
    }
    int words_status = 0;
    assert(waitpid(words_child, &words_status, 0) == words_child && WIFEXITED(words_status) &&
           WEXITSTATUS(words_status) == 0);
    const auto hot_child = fork();
    assert(hot_child >= 0);
    if (!hot_child) {
        test_recent_pages();
        std::fflush(stdout);
        _exit(0);
    }
    int hot_status = 0;
    assert(waitpid(hot_child, &hot_status, 0) == hot_child && WIFEXITED(hot_status) && WEXITSTATUS(hot_status) == 0);
    const Case cases[] = {
        {},
        {true, true, false, false, true, true, true, true, true},
        {true, true, true},
        {false, false, false, true, false, true},
        {false, false, false, false, true, true, true, true, true},
    };
    for (const auto& test : cases) {
        auto child = fork();
        assert(child >= 0);
        if (!child) {
            scenario = test;
            run();
            std::fflush(stdout);
            _exit(0);
        }
        int status = 0;
        assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }
    std::puts("PASS metadata cache LZ4/Zstd/dictionary, arena growth, bounded repacking, fragmentation and concurrent "
              "faults");
}
