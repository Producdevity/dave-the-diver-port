#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <sys/mman.h>

namespace ManagedHeap {
template <class Heap> struct FreeHeap {
    static constexpr size_t max_bytes = 32 * 1024 * 1024, scan_limit = 256;
    using World = void (*)();
    using Unmap = void (*)(void*, size_t);
    struct Result {
        size_t scanned{}, blocks{}, bytes{}, resident_bytes{};
        bool valid = true;
    };
    static Result reclaim(uintptr_t base, World stop, World start, Unmap unmap, size_t budget = max_bytes) {
        Result result;
        if (!base || !stop || !start || !unmap || !budget || budget > max_bytes || budget % 4096) {
            result.valid = false;
            return result;
        }
        struct Resume { World start; ~Resume() { start(); } };
        struct Extent { uintptr_t header, address; size_t bytes; };
        Extent plan[scan_limit];
        uintptr_t visited[scan_limit];
        size_t planned = 0, selected = 0;
        stop();
        Resume resume{start};
        const auto sections = Heap::word(base + 0xde456e0);
        if (!sections || sections > 4096 || Heap::word(base + 0xde452f8) != 4096) {
            result.valid = false;
            return result;
        }
        auto contained = [&](uintptr_t address, size_t bytes) {
            if (!bytes || address > UINTPTR_MAX - bytes)
                return false;
            const auto end = address + bytes;
            auto cursor = address;
            for (size_t step = 0; step < sections && cursor < end; ++step) {
                bool found = false;
                for (size_t i = 0; i < sections; ++i) {
                    const auto record = base + 0xdc32dd0 + 0x864e0 + i * 16;
                    const auto first = Heap::word(record), length = Heap::word(record + 8);
                    if (length && length <= 128 * 1024 * 1024 && first <= UINTPTR_MAX - length &&
                        first <= cursor && cursor - first < length) {
                        cursor = std::min(end, first + length);
                        found = true;
                        break;
                    }
                }
                if (!found)
                    return false;
            }
            return cursor == end;
        };
        for (int bin = 60; bin >= 0 && result.scanned < scan_limit; --bin) {
            auto block = Heap::word(base + 0xde45310 + bin * 8);
            while (block && result.scanned < scan_limit) {
                if (block % 4096 || !contained(block, 4096)) {
                    result.valid = false;
                    return result;
                }
                for (size_t i = 0; i < result.scanned; ++i)
                    if (visited[i] == block) {
                        result.valid = false;
                        return result;
                    }
                visited[result.scanned++] = block;
                const auto header = Heap::header(block, false);
                if (!header || !(*reinterpret_cast<const unsigned char*>(header + 25) & 4)) {
                    result.valid = false;
                    return result;
                }
                const auto next = Heap::word(header);
                if (!(*reinterpret_cast<const unsigned char*>(header + 25) & 2)) {
                    const auto bytes = Heap::word(header + 32);
                    if (!bytes || bytes % 4096 || !contained(block, bytes)) {
                        result.valid = false;
                        return result;
                    }
                    if (bytes <= budget - selected) {
                        // Coalescing can leave hb_block stale; the native traversal uses the free-list address.
                        plan[planned++] = {header, block, bytes};
                        selected += bytes;
                    }
                }
                block = next;
            }
        }
        unsigned char resident[max_bytes / 4096];
        for (size_t i = 0; i < planned; ++i) {
            const auto& extent = plan[i];
            if (mincore(reinterpret_cast<void*>(extent.address), extent.bytes, resident)) {
                result.valid = false;
                return result;
            }
            for (size_t j = 0; j < extent.bytes / 4096; ++j)
                result.resident_bytes += bool(resident[j] & 1) * 4096;
        }
        for (size_t i = 0; i < planned; ++i) {
            const auto& extent = plan[i];
            const auto before = Heap::word(base + 0xdc32e70);
            unmap(reinterpret_cast<void*>(extent.address), extent.bytes);
            *reinterpret_cast<unsigned char*>(extent.header + 25) |= 2;
            result.bytes += extent.bytes;
            ++result.blocks;
            if (Heap::word(base + 0xdc32e70) != before + extent.bytes) {
                result.valid = false;
                return result;
            }
        }
        return result;
    }
};
} // namespace ManagedHeap
