#include <initializer_list>
#include "../src/runtime/memory/metadata_cache.h"
#include "../src/runtime/memory/type_query_hooks.h"
#include <cassert>
#include <thread>
#include <stdexcept>
#ifdef NDEBUG
#error Assertions must remain enabled
#endif
extern "C" void* page_codec_test_malloc(size_t) {
    std::abort();
}
extern "C" void* page_codec_test_calloc(size_t, size_t) {
    std::abort();
}
extern "C" void* page_codec_test_realloc(void*, size_t) {
    std::abort();
}
static void world() {}
static bool enabled = true, changed = false;
static std::atomic<unsigned> calls{0};
struct Kind {
    Kind* parent;
    bool interface;
};
static Kind root{nullptr, false}, child{&root, false}, other{nullptr, false}, interface{nullptr, true};
static bool active() {
    return enabled;
}
static bool original(void* first, void* second, bool interfaces) {
    ++calls;
    if (first == reinterpret_cast<void*>(1))
        throw std::runtime_error("original error");
    if (!first || !second)
        return false;
    if (changed)
        return false;
    auto* p = static_cast<Kind*>(first);
    auto* target = static_cast<Kind*>(second);
    for (; p; p = p->parent)
        if (p == target)
            return true;
    return interfaces && target->interface;
}
int main() {
    TypeQueries::active = active;
    TypeQueries::original_subclass = original;
    assert(TypeQueries::subclass(&child, &root, false));
    auto n = calls.load();
    assert(TypeQueries::subclass(&child, &root, false) && calls == n);
    assert(!TypeQueries::subclass(&child, &interface, false));
    assert(TypeQueries::subclass(&child, &interface, true));
    assert(!TypeQueries::subclass(nullptr, &root, false));
    assert(!TypeQueries::subclass(&other, &root, false));
    for (unsigned i = 0; i < 2; ++i) {
        bool threw = false;
        try {
            TypeQueries::subclass(reinterpret_cast<void*>(1), &root, false);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        assert(threw);
    }
    enabled = false;
    n = calls.load();
    assert(TypeQueries::subclass(&child, &root, false) && calls == n + 1);
    enabled = true;
    std::thread threads[8];
    for (auto& t : threads)
        t = std::thread([] {
            for (unsigned i = 0; i < 8192; ++i) {
                assert(TypeQueries::subclass(&child, &root, false));
                assert(!TypeQueries::subclass(&other, &root, true));
            }
        });
    for (auto& t : threads)
        t.join();
    assert(!TypeQueries::mismatches && TypeQueries::checks > 0);
    changed = true;
    for (unsigned i = 0; i < 256 && TypeQueries::valid; ++i)
        TypeQueries::subclass(&child, &root, false);
    assert(!TypeQueries::valid && TypeQueries::mismatches == 1);
    assert(!TypeQueries::subclass(&child, &root, false));
    changed = false;
    TypeQueries::clear();
    TypeQueries::valid = true;
    auto* image =
        static_cast<unsigned char*>(mmap(nullptr, 0x5c30000, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(image != MAP_FAILED);
    for (auto offset : {uintptr_t(0x5bd4704), uintptr_t(0x5bd4f2c), uintptr_t(0x5c2fdac),
                        uintptr_t(0x5c1e1c0), uintptr_t(0x549b000)})
        assert(!mprotect(image + (offset & ~uintptr_t(4095)), 4096, PROT_READ | PROT_WRITE));
    auto* export_branch = reinterpret_cast<uint32_t*>(image + 0x5bd4704);
    *export_branch = 0x14000000u | uint32_t((0x5c2fdac - 0x5bd4704) / 4);
    *reinterpret_cast<uint32_t*>(image + 0x5bd4f2c) = 0x14000000u | uint32_t((0x5c1e1c0 - 0x5bd4f2c) / 4);
    const uint32_t subclass[] = {0xa9be57fe, 0xa9014ff4, 0x2a0203f5, 0xaa0103f3,
                                 0x2a1503e0, 0xa9414ff4, 0xa8c257fe, 0xd65f03c0};
    std::memcpy(image + 0x5c2fdac, subclass, sizeof subclass);
    const uint32_t parameter[] = {0x39414800, 0xd65f03c0, 0x52800320, 0xd65f03c0};
    std::memcpy(image + 0x5c1e1c0, parameter, sizeof parameter);
    for (auto offset : {uintptr_t(0x5bd4704), uintptr_t(0x5bd4f2c), uintptr_t(0x5c2fdac),
                        uintptr_t(0x5c1e1c0), uintptr_t(0x549b000)})
        assert(!mprotect(image + (offset & ~uintptr_t(4095)), 4096, PROT_READ | PROT_EXEC));
    TypeQueryHooks::install(uintptr_t(image));
    auto subtype = reinterpret_cast<bool (*)(void*, void*, bool)>(image + 0x5c2fdac);
    assert(subtype(&child, &root, true));
    assert(!subtype(&child, &root, false));
    auto get_parameters = reinterpret_cast<unsigned (*)(void*)>(image + 0x5c1e1c0);
    auto neighbor = reinterpret_cast<unsigned (*)()>(image + 0x5c1e1c8);
    assert(neighbor() == 25);
    assert(!std::memcmp(image + 0x5c1e1c4, parameter + 1, 12));
    unsigned char ordinary[128]{};
    ordinary[0x52] = 233;
    assert(get_parameters(ordinary) == 233);
    auto* arena = static_cast<unsigned char*>(
        mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(arena != MAP_FAILED);
    std::memset(arena, 0x42, 8192);
    for (unsigned i = 0; i < 64; ++i)
        arena[i * 128 + 0x52] = i;
    assert(MetadataCompressedCache::install({}, arena, 8192, world, world));
    auto before = MetadataCompressedCache::restored.load();
    for (unsigned round = 0; round < 32; ++round)
        for (unsigned i = 0; i < 64; ++i)
            assert(get_parameters(arena + i * 128) == i);
    assert(MetadataCompressedCache::restored.load() == before && TypeQueries::parameter_reads == 2048);
    arena[0x52] = 201;
    assert(MetadataCompressedCache::restored.load() == before + 1);
    MetadataCompressedCache::RepackStep step;
    assert(MetadataCompressedCache::repack_concurrent(1, 0, step) && step.added == 1);
    assert(get_parameters(arena) == 201 && MetadataCompressedCache::restored.load() == before + 1);
    assert(neighbor() == 25);
    std::puts(
        "PASS original subclass arguments/results, exceptions, disabled cache, concurrent queries and "
        "mismatch fallback; native entry/prologue and 4-byte getter hook preserve adjacent function; 2048 "
        "compressed parameter reads with no restores, ordinary fallback and rewritten/reencoded byte");
}
