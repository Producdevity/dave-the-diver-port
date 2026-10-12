#pragma once
#include "../../../third_party/lz4/lz4.h"
#define ZSTD_STATIC_LINKING_ONLY
#include "../../../third_party/zstd/lib/zstd.h"
#include <atomic>
#include <climits>
#include <cstring>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace ColdManagedCodec {
constexpr size_t page_size = 4096;
constexpr unsigned decoder_count = 8;
static_assert(std::atomic<unsigned>::is_always_lock_free);
inline bool zstd;
inline ZSTD_CCtx* compressor;
inline ZSTD_DCtx* contexts[decoder_count];
inline std::atomic<unsigned> claimed{0};
inline size_t workspace_bytes;

inline void* workspace(size_t bytes) {
    auto memory = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory == MAP_FAILED)
        return nullptr;
    std::memset(memory, 0, bytes);
    workspace_bytes += (bytes + page_size - 1) & ~(page_size - 1);
    return memory;
}

inline bool initialize() {
    if (zstd)
        return true;
    const size_t cbytes = ZSTD_estimateCCtxSize(1), dbytes = ZSTD_estimateDCtxSize();
    if (ZSTD_isError(cbytes) || ZSTD_isError(dbytes) || cbytes > 4 * 1024 * 1024 || dbytes > 256 * 1024)
        return false;
    auto memory = workspace(cbytes);
    if (!memory)
        return false;
    compressor = ZSTD_initStaticCCtx(memory, cbytes);
    if (!compressor)
        return false;
    for (auto& context : contexts) {
        memory = workspace(dbytes);
        if (!memory)
            return false;
        context = ZSTD_initStaticDCtx(memory, dbytes);
        if (!context)
            return false;
    }
    zstd = true;
    return true;
}

inline int compress(const char* source, char* dest, size_t capacity, bool fast = false) {
    if (!source || !dest || !capacity || capacity > INT_MAX)
        return -1;
    if (!zstd || fast)
        return LZ4_compress_default(source, dest, page_size, int(capacity));
    const auto size = ZSTD_compressCCtx(compressor, dest, capacity, source, page_size, 1);
    return ZSTD_isError(size) ? -1 : int(size);
}

inline int decode(const char* source, int size, char* dest, bool zstd_page = true) {
    if (!source || !dest || size <= 0)
        return -1;
    if (!zstd || !zstd_page)
        return LZ4_decompress_safe(source, dest, size, page_size);
    constexpr unsigned mask = (1u << decoder_count) - 1;
    unsigned slot;
    for (;;) {
        auto bits = claimed.load(std::memory_order_relaxed);
        if ((bits & mask) == mask) {
            syscall(SYS_sched_yield);
            continue;
        }
        slot = __builtin_ctz((~bits) & mask);
        if (claimed.compare_exchange_weak(bits, bits | (1u << slot), std::memory_order_acquire,
                                          std::memory_order_relaxed))
            break;
    }
    const auto result = ZSTD_decompressDCtx(contexts[slot], dest, page_size, source, size);
    claimed.fetch_and(~(1u << slot), std::memory_order_release);
    return ZSTD_isError(result) ? -1 : int(result);
}
}
