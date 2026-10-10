#include "../src/runtime/memory/free_pages.h"
#include "../src/runtime/memory/object_index.h"
#include "../src/runtime/memory/shader_cache.h"
#include <cassert>
#include <cstdlib>
#include <sys/wait.h>
#include <thread>
#include <vector>
namespace ShaderCacheFixture {
static unsigned char source[40];
static unsigned loads, clears;
static bool failure;
static bool load(void *self, unsigned index) {
    assert(index == 0);
    ++loads;
    auto chunk = UnityMemory::ShaderCache::read<unsigned char *>(self, 0);
    auto bytes = static_cast<unsigned char *>(std::malloc(sizeof source));
    std::memcpy(bytes, source, sizeof source);
    std::memcpy(chunk, &bytes, sizeof bytes);
    *reinterpret_cast<size_t *>(chunk + 0x10) = sizeof source;
    return !failure;
}
static void clear(void *chunk) {
    ++clears;
    std::free(UnityMemory::ShaderCache::read<void *>(chunk, 0));
    std::memset(chunk, 0, 32);
}
} // namespace ShaderCacheFixture
static void testShaderCacheLifetime() {
    using namespace ShaderCacheFixture;
    auto old_load = UnityMemory::ShaderCache::load_chunk;
    auto old_clear = UnityMemory::ShaderCache::clear_chunk;
    UnityMemory::ShaderCache::load_chunk = load;
    UnityMemory::ShaderCache::clear_chunk = clear;
    uint32_t header[] = {2, 28, 5, 0, 33, 7, 0};
    std::memcpy(source, header, sizeof header);
    for (unsigned i = 28; i < sizeof source; ++i)
        source[i] = i;
    alignas(8) unsigned char cache[0x130]{}, chunk[32]{};
    *reinterpret_cast<void **>(cache) = chunk;
    *reinterpret_cast<size_t *>(cache + 0x10) = 1;
    void *a = nullptr, *b = nullptr;
    unsigned an = 0, bn = 0;
    assert(UnityMemory::ShaderCache::get_program(cache, 0, &a, &an) && an == 5);
    assert(UnityMemory::ShaderCache::get_program(cache, 1, &b, &bn) && bn == 7 && loads == 1);
    UnityMemory::ShaderCache::release_program(cache, 0);
    assert(!std::memcmp(b, source + 33, bn) && clears == 0);
    UnityMemory::ShaderCache::release_program(cache, 1);
    assert(clears == 1 && !UnityMemory::ShaderCache::read<void *>(chunk, 0));
    assert(UnityMemory::ShaderCache::get_program(cache, 0, &a, &an) && loads == 2 && !std::memcmp(a, source + 28, an));
    assert(!UnityMemory::ShaderCache::get_program(cache, 2, &b, &bn) && !b && !bn && clears == 1);
    UnityMemory::ShaderCache::release_program(cache, 0);
    assert(clears == 2);
    assert(!UnityMemory::ShaderCache::get_program(cache, UINT32_MAX, &b, &bn) && !b && !bn && clears == 3);
    failure = true;
    assert(!UnityMemory::ShaderCache::get_program(cache, 0, &a, &an) && !a && !an && clears == 4);
    failure = false;
    std::vector<std::thread> threads;
    for (unsigned t = 0; t < 4; ++t)
        threads.emplace_back([&] {
            for (unsigned i = 0; i < 100; ++i) {
                void *p = nullptr;
                unsigned size = 0;
                assert(UnityMemory::ShaderCache::get_program(cache, 1, &p, &size) && size == 7);
                std::this_thread::yield();
                assert(!std::memcmp(p, source + 33, size));
                UnityMemory::ShaderCache::release_program(cache, 1);
            }
        });
    for (auto &thread : threads)
        thread.join();
    assert(UnityMemory::ShaderCache::readers.empty() && !UnityMemory::ShaderCache::read<void *>(chunk, 0));
    UnityMemory::ShaderCache::load_chunk = old_load;
    UnityMemory::ShaderCache::clear_chunk = old_clear;
    puts("PASS shader cache byte parity, nested and concurrent readers, final release, reload and failed reads");
}
static void testJobFreePages() {
    const size_t page = sysconf(_SC_PAGESIZE), size = 8 * page;
    UnityMemory::JobPages::page_size = page;
    auto data = static_cast<unsigned char *>(
        mmap(nullptr, 3 * size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(data != MAP_FAILED);
    std::memset(data, 0xa5, 3 * size);
    alignas(8) unsigned char control[0x800]{};
    *reinterpret_cast<unsigned *>(control + 0x7c0) = 1;
    *reinterpret_cast<unsigned *>(control + 0x490) = 3;
    *reinterpret_cast<uint64_t *>(control + 0x768) = 3;
    for (unsigned i = 0; i < 3; ++i) {
        *reinterpret_cast<uintptr_t *>(control + 0x88 + i * 16) = reinterpret_cast<uintptr_t>(data + i * size);
        *reinterpret_cast<size_t *>(control + 0x90 + i * 16) = size;
    }
    *reinterpret_cast<int64_t *>(control + 0x518 + 2 * 8) = size;
    unsigned char before[sizeof control];
    std::memcpy(before, control, sizeof control);
    auto result = UnityMemory::JobPages::discard_free(control);
    assert(result.blocks == 1 && result.bytes == size && result.resident == size);
    assert(!std::memcmp(before, control, sizeof control));
    for (size_t i = 0; i < size; ++i)
        assert(data[i] == 0xa5 && data[i + size] == 0 && data[i + 2 * size] == 0xa5);
    std::memset(data + size, 0x5a, size);
    for (size_t i = 0; i < size; ++i)
        assert(data[i + size] == 0x5a);
    *reinterpret_cast<unsigned *>(control + 0x7c0) = 2;
    result = UnityMemory::JobPages::discard_free(control);
    assert(result.blocks == 1 && result.resident == size);
    assert(munmap(data, 3 * size) == 0);
    puts("PASS free job blocks discard; current/live blocks and allocator metadata preserved; reuse succeeds");
}

static void testFreeBlockBoundaries() {
    using namespace UnityMemory::FreePages;
    page_size = sysconf(_SC_PAGESIZE);
    auto bytes = 8 * page_size;
    auto data =
        static_cast<unsigned char *>(mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(data != MAP_FAILED);
    std::memset(data, 0xa5, bytes);
    auto block = data + page_size - 24;
    reinterpret_cast<size_t *>(block)[1] = (4 * page_size) | 1;
    void *link = data;
    std::memcpy(block + 16, &link, sizeof link);
    discard(block);
    assert(reinterpret_cast<size_t *>(block)[1] == ((4 * page_size) | 1));
    assert(!std::memcmp(block + 16, &link, sizeof link));
    for (size_t i = 0; i < bytes; ++i) {
        if (i >= 2 * page_size && i < 4 * page_size)
            assert(data[i] == 0);
        else if (i < page_size - 24 || i >= page_size)
            assert(data[i] == 0xa5);
    }
    std::memset(data + 2 * page_size, 0x57, 2 * page_size);
    for (size_t i = 2 * page_size; i < 4 * page_size; ++i)
        assert(data[i] == 0x57);
    assert(munmap(data, bytes) == 0);
    puts("PASS free TLSF pages preserve headers, links, adjacent live bytes and reuse");
}
static unsigned rehashes;
static void testIndexDensity() {
    using namespace UnityMemory::ObjectIndex;
    constexpr size_t arena_size = 0x1891000, capacity = 262144;
    auto arena = static_cast<unsigned char *>(
        mmap(nullptr, arena_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(arena != MAP_FAILED);
    base = reinterpret_cast<uintptr_t>(arena);
    alignas(8) unsigned char manager[0x80]{}, owner[0x88]{};
    *reinterpret_cast<void **>(arena + 0x1890c80) = manager;
    *reinterpret_cast<void **>(manager + 0x70) = owner;
    auto map = reinterpret_cast<Map *>(owner + 0x68);
    std::vector<uint64_t> data(capacity * 4, UINT64_MAX);
    *map = {data.data(), uint32_t((capacity - 1) * 32), 1, 0, 0, 9};
    data[0] = 17;
    data[1] = 29;
    data[2] = 31;
    data[3] = 37;
    original_rehash = +[](Map *, int) { ++rehashes; };
    rehash(map, int(capacity * 2 - 1) * 32);
    const unsigned reserve = (capacity + 4) / 5;
    assert(rehashes == 0 && map->count == 1 && map->remaining == capacity - 1 - reserve);
    assert(data[0] == 17 && data[1] == 29 && data[2] == 31 && data[3] == 37);
    Map other = *map;
    rehash(&other, int(capacity * 2 - 1) * 32);
    assert(rehashes == 1 && other.remaining == map->remaining);
    rehash(map, int(map->mask));
    assert(rehashes == 2);
    map->count = capacity * 4 / 5 + 1;
    rehash(map, int(capacity * 2 - 1) * 32);
    assert(rehashes == 3);
    base = 0;
    original_rehash = nullptr;
    assert(munmap(arena, arena_size) == 0);
    puts("PASS serialized index retains records, reserves empty buckets and delegates unrelated/dense maps");
}
int main() {
    testShaderCacheLifetime();
    testJobFreePages();
    testFreeBlockBoundaries();
    testIndexDensity();
}
