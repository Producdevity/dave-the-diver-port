#if !defined(__linux__) || !defined(__aarch64__)
#error Requires_ARM64_Linux
#endif
#ifdef NDEBUG
#error assertions_required
#endif
#include "../src/runtime/memory/metadata_cache.h"
#include <cassert>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <sys/wait.h>
#include <vector>

using namespace MetadataCompressedCache;
extern "C" void* page_codec_test_malloc(size_t) { std::abort(); }
extern "C" void* page_codec_test_calloc(size_t, size_t) { std::abort(); }
extern "C" void* page_codec_test_realloc(void*, size_t) { std::abort(); }
static char* memory;
static size_t total;
static bool entropy;
static unsigned world_stops;
static constexpr size_t recent_budget = 8;
static void stop() { ++world_stops; }
static void start() {}
static unsigned char pattern(size_t page, size_t byte, bool changed = true) {
    if (changed && byte == 63) return static_cast<unsigned char>(0xa0 + page % 31);
    if (byte >= 64 && byte < 72) return 0;
    if (!entropy) return static_cast<unsigned char>(page * 7 + byte % 97);
    uint32_t x = uint32_t(page * 2048 + byte % 2048);
    x ^= x >> 16; x *= 0x85ebca6b; x ^= x >> 13; x *= 0xc2b2ae35; x ^= x >> 16;
    return static_cast<unsigned char>(x & 15);
}
static void setup(size_t n, bool fragmented) {
    total = n; entropy = fragmented;
    memory = static_cast<char*>(mmap(nullptr, n * 4096, PROT_READ | PROT_WRITE,
                                    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(memory != MAP_FAILED);
    for (size_t page = 0; page < total; ++page)
        for (size_t byte = 0; byte < 4096; ++byte)
            memory[page * 4096 + byte] = char(pattern(page, byte, false));
    assert(install({true, false, true, false, recent_budget}, memory, n * 4096, stop, start));
    for (size_t page = 0; page < total; ++page)
        memory[page * 4096 + 63] = char(pattern(page, 63));
    assert(retained_pages == recent_budget);
    RepackStep seeded;
    assert(repack_concurrent(total, 0, seeded));
    assert(seeded.added == total - recent_budget && world_stops == 1);
    for (size_t page = 0; page < total - recent_budget; ++page)
        assert(pages[page].state.load() == 1 && !pages[page].codec);
}
static void verify() {
    std::vector<unsigned> expected_references(capacity_pages, 0);
    PackerGuard guard;
    packing.store(true, std::memory_order_release);
    while (decoders.load(std::memory_order_acquire)) syscall(SYS_sched_yield);
    alignas(8) char decoded[4096];
    size_t payload = 0, compressed = 0, retained = 0;
    for (size_t i = 0; i < total; ++i) {
        auto& page = pages[i];
        const auto state = page.state.load();
        assert(state <= 1);
        retained += page.retained;
        const char* bytes = memory + i * 4096;
        if (state == 1) {
            assert(!page.retained);
            assert(MetadataPageCodec::decode(encoded + page.offset, page.length, decoded, page.codec) == 4096);
            bytes = decoded; payload += page.length; ++compressed;
            for (size_t j = page.offset / 4096; j <= (page.offset + page.length - 1) / 4096; ++j)
                ++expected_references[j];
        }
        for (size_t byte = 0; byte < 4096; ++byte)
            assert(static_cast<unsigned char>(bytes[byte]) == pattern(i, byte));
    }
    size_t storage = 0;
    for (size_t i = 0; i < capacity_pages; ++i) {
        assert(references[i].load() == expected_references[i]);
        storage += expected_references[i] != 0;
    }
    assert(payload == live_encoded.load() && storage * 4096 == storage_bytes());
    assert(encoded_pages >= restored.load() && encoded_pages - restored.load() == compressed);
    assert(retained == recent_budget && retained_pages == recent_budget && world_stops == 1);
    packing.store(false, std::memory_order_release);
}
__attribute__((noinline)) static uint64_t read64(const char* address) {
    uint64_t value;
    asm volatile("ldr %0,[%1]" : "=r"(value) : "r"(address) : "memory");
    return value;
}
static void emulated_cache_conversion() {
    setup(128, false);
    const auto reader = reinterpret_cast<uintptr_t>(read64);
    assert(MetadataLoadEmulator::initialize(reader, reader + 64));
    MetadataLoadEmulator::enabled.store(true, std::memory_order_release);
    unsigned char bytes[8];
    for (size_t i = 0; i < sizeof bytes; ++i) bytes[i] = pattern(0, 8 + i);
    uint64_t expected;
    std::memcpy(&expected, bytes, sizeof expected);
    const auto before_reads = MetadataLoadEmulator::reads.load();
    const auto before_decodes = MetadataLoadEmulator::decodes.load();
    const auto before_restores = restored.load(), version = pages[0].version;
    assert(read64(memory + 8) == expected);
    assert(MetadataLoadEmulator::decodes.load() == before_decodes + 1);
    assert(read64(memory + 8) == expected);
    assert(MetadataLoadEmulator::reads.load() == before_reads + 2 &&
           MetadataLoadEmulator::decodes.load() == before_decodes + 1);
    assert(pages[0].state.load() == 1 && !pages[0].codec && pages[0].emulated_reads == 2);
    cold_cursor = 0;
    RepackStep converted;
    assert(repack_concurrent(total, 3000000, converted) && !converted.added && !converted.compacted);
    assert(pages[0].state.load() == 1 && pages[0].codec && pages[0].version == version + 1 &&
           pages[0].emulated_reads == 0 && restored.load() == before_restores);
    assert(read64(memory + 8) == expected);
    assert(MetadataLoadEmulator::decodes.load() == before_decodes + 2);
    assert(read64(memory + 8) == expected);
    assert(MetadataLoadEmulator::reads.load() == before_reads + 4 &&
           MetadataLoadEmulator::decodes.load() == before_decodes + 2);
    assert(pages[0].state.load() == 1 && pages[0].emulated_reads == 2 && restored.load() == before_restores);
    bool new_version_cached = false;
    for (size_t i = 0; i < 64; ++i)
        new_version_cached |= MetadataLoadEmulator::entries[i].address == uintptr_t(memory) &&
                              MetadataLoadEmulator::entries[i].version == version + 1;
    assert(new_version_cached);
    MetadataLoadEmulator::enabled.store(false, std::memory_order_release);
    verify();
    std::puts("PASS metadata maintenance actual ARM64 emulated load: old-version miss/hit, concurrent cold conversion, new-version miss/hit, exact bytes, emulated-read reset, no physical restore or additional world stop");
}
static void disabled_compaction() {
    setup(8192, true);
    verify();
    const auto extent = encoded_size, restores = restored.load();
    std::vector<unsigned> offsets(total);
    std::vector<uint64_t> versions(total);
    for (size_t i = 0; i < total; ++i) { offsets[i] = pages[i].offset; versions[i] = pages[i].version; }
    bool crossed = false;
    size_t rounds = 0;
    for (; rounds < total + 64; ++rounds) {
        RepackStep result;
        assert(repack_concurrent(128, 3000000, result) && !result.added && !result.compacted);
        assert(encoded_size == extent && restored.load() == restores);
        for (size_t i = 0; i < total - recent_budget; ++i) {
            assert(pages[i].state.load() == 1 && pages[i].offset == offsets[i]);
            assert(pages[i].version == versions[i] + bool(pages[i].codec));
        }
        if (fragmentation_bytes() > 4 * 1024 * 1024) { crossed = true; break; }
    }
    assert(crossed);
    const auto storage = storage_bytes(), payload = live_encoded.load();
    verify();
    // Quiescent fixture-only toggle isolates the existing compaction option on this exact graph.
    options.cold_upgrade = false;
    options.compact_fragmentation = true;
    RepackStep enabled;
    assert(repack_concurrent(128, 3000000, enabled) && !enabled.added && enabled.compacted);
    assert(storage > storage_bytes() + 4 * 1024 * 1024 && live_encoded.load() == payload);
    assert(!restored.load() && encoded_pages == total - recent_budget);
    verify();
    std::printf("PASS metadata maintenance disabled compaction preserved offsets above 4MiB fragmentation; enabling compaction recovered identical graph without additions, batches=%zu\n", rounds + 1);
}
int main() {
    for (unsigned test = 0; test < 2; ++test) {
        const auto child = fork(); assert(child >= 0);
        if (!child) {
            alarm(120);
            if (test == 0) emulated_cache_conversion();
            else disabled_compaction();
            std::fflush(stdout); _exit(0);
        }
        int status = 0;
        assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }
}
