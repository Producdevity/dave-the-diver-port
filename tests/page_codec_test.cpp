#include "../src/runtime/memory/page_codec.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
#include <sys/wait.h>

static thread_local bool watching;
static std::atomic<unsigned> allocations{0};
extern "C" void* page_codec_test_malloc(size_t size) { if (watching) ++allocations; return malloc(size); }
extern "C" void* page_codec_test_calloc(size_t size, size_t count) { if (watching) ++allocations; return calloc(size, count); }
extern "C" void* page_codec_test_realloc(void* memory, size_t size) { if (watching) ++allocations; return realloc(memory, size); }

using Page = std::array<char, MetadataPageCodec::page_size>;
using Encoded = std::array<char, 4160>;

static void check(bool use_zstd, bool dictionary) {
    std::vector<Page> pages(256);
    uint32_t random = 0x84ae19b3;
    for (size_t i = 0; i < pages.size(); ++i) {
        for (size_t j = 0; j < pages[i].size(); ++j) {
            random ^= random << 13;
            random ^= random >> 17;
            random ^= random << 5;
            pages[i][j] = i % 3 == 0 ? char(random) : char((j + i * 17) % (i % 3 == 1 ? 16 : 251));
        }
    }
    assert(MetadataPageCodec::initialize(use_zstd));
    assert(MetadataPageCodec::initialize(use_zstd));
    if (dictionary) {
        assert(!MetadataPageCodec::prepare_dictionary(nullptr, 65536, true));
        assert(!MetadataPageCodec::prepare_dictionary(pages[0].data(), 65535, true));
        assert(!MetadataPageCodec::prepare_dictionary(pages[0].data(), 65537, true));
    }
    assert(MetadataPageCodec::prepare_dictionary(reinterpret_cast<const char*>(pages.data()), pages.size() * sizeof(Page), dictionary));
    if (dictionary) assert(!MetadataPageCodec::prepare_dictionary(pages[0].data(), 65536, true));
    std::vector<Encoded> encoded(pages.size());
    std::vector<int> sizes(pages.size());
    Page restored;
    Encoded fast;
    for (size_t i = 0; i < pages.size(); ++i) {
        watching = true;
        sizes[i] = MetadataPageCodec::compress(pages[i].data(), encoded[i].data(), encoded[i].size());
        assert(sizes[i] > 0);
        assert(MetadataPageCodec::decode(encoded[i].data(), sizes[i], restored.data()) == sizeof(Page));
        assert(restored == pages[i]);
        const auto size = MetadataPageCodec::compress(pages[i].data(), fast.data(), fast.size(), true);
        assert(size > 0 && MetadataPageCodec::decode(fast.data(), size, restored.data(), false) == sizeof(Page));
        assert(restored == pages[i]);
        assert(MetadataPageCodec::decode(encoded[i].data(), sizes[i] - 1, restored.data()) < 0);
        watching = false;
    }
    assert(MetadataPageCodec::compress(nullptr, fast.data(), fast.size()) < 0);
    assert(MetadataPageCodec::compress(pages[0].data(), nullptr, fast.size()) < 0);
    assert(MetadataPageCodec::compress(pages[0].data(), fast.data(), size_t(INT_MAX) + 1) < 0);
    assert(MetadataPageCodec::compress(pages[0].data(), fast.data(), 1) <= 0);
    assert(MetadataPageCodec::decode(nullptr, 1, restored.data()) < 0);
    assert(MetadataPageCodec::decode(fast.data(), -1, restored.data()) < 0);
    assert(MetadataPageCodec::decode(fast.data(), 1, nullptr) < 0);
    std::vector<std::thread> workers;
    for (unsigned worker = 0; worker < 16; ++worker) {
        workers.emplace_back([&, worker] {
            Page decoded;
            for (unsigned repeat = 0; repeat < 8; ++repeat) {
                for (size_t i = worker; i < pages.size(); i += 16) {
                    watching = true;
                    assert(MetadataPageCodec::decode(encoded[i].data(), sizes[i], decoded.data()) == sizeof(Page));
                    watching = false;
                    assert(decoded == pages[i]);
                }
            }
        });
    }
    for (auto& worker : workers) worker.join();
    assert(!allocations.load());
    assert(!MetadataPageCodec::claimed.load());
    assert(MetadataPageCodec::workspace_bytes < 6 * 1024 * 1024);
}

int main() {
    for (int mode = 0; mode < 3; ++mode) {
        const pid_t child = fork();
        assert(child >= 0);
        if (!child) { check(mode != 0, mode == 2); _exit(0); }
        int status;
        assert(waitpid(child, &status, 0) == child);
        assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }
    puts("PASS page codecs: LZ4, Zstandard, raw dictionary, truncated input, allocation-free operations and concurrent decoding");
}
