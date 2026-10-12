#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>
namespace MetadataLoadEmulator {
struct Entry {
    uintptr_t address = 0;
    uint64_t version = 0;
    alignas(8) char bytes[4096];
};
inline Entry* entries;
inline uintptr_t module_begin, module_end;
inline unsigned cursor;
inline std::atomic_flag gate = ATOMIC_FLAG_INIT;
inline std::atomic<bool> enabled{false};
inline std::atomic<uint64_t> reads{0}, decodes{0};
inline bool initialize(uintptr_t begin, uintptr_t end) {
    if (entries || !begin || end <= begin)
        return false;
    entries = static_cast<Entry*>(reinterpret_cast<void*>(syscall(
        SYS_mmap, nullptr, 64 * sizeof(Entry), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0)));
    if (entries == MAP_FAILED) {
        entries = nullptr;
        return false;
    }
    module_begin = begin;
    module_end = end;
    return true;
}
struct Load {
    uintptr_t address = 0, updated = 0;
    unsigned destination = 0, second = 31, bytes = 0, count = 1, base = 0;
    bool writeback = false, vector = false;
};
inline bool adjust(uintptr_t origin, int64_t offset, uintptr_t& result) {
    if (offset < 0) {
        auto n = uint64_t(0) - uint64_t(offset);
        if (origin < n)
            return false;
        result = origin - n;
    } else {
        auto n = uint64_t(offset);
        if (origin > UINTPTR_MAX - n)
            return false;
        result = origin + n;
    }
    return true;
}
inline bool identify(uint32_t ins, const ucontext_t& context, uintptr_t fault, Load& load) {
    load = {};
    load.destination = ins & 31;
    load.base = (ins >> 5) & 31;
    const auto origin =
        uintptr_t(load.base == 31 ? context.uc_mcontext.sp : context.uc_mcontext.regs[load.base]);
    const unsigned size = ins >> 30;
    int64_t offset = 0;
    unsigned mode = 2;
    if ((ins & 0x3fc00000) == 0x39400000) {
        load.bytes = 1u << size;
        offset = int64_t((ins >> 10) & 4095) * load.bytes;
    } else if ((ins & 0x3f400000) == 0x3d400000) {
        load.vector = true;
        if ((ins & (1u << 23)) && size)
            return false;
        load.bytes = ins & (1u << 23) ? 16 : 1u << size;
        offset = int64_t((ins >> 10) & 4095) * load.bytes;
    } else if ((ins & 0x3fe00000) == 0x38400000) {
        load.bytes = 1u << size;
        mode = (ins >> 10) & 3;
        if (mode == 2)
            return false;
        load.writeback = mode != 0;
        int v = int((ins >> 12) & 511);
        if (v & 256)
            v -= 512;
        offset = v;
    } else if ((ins & 0x3fe00c00) == 0x38600800) {
        load.bytes = 1u << size;
        const unsigned rm = (ins >> 16) & 31, option = (ins >> 13) & 7, shift = ins & (1u << 12) ? size : 0;
        uint64_t v = rm == 31 ? 0 : context.uc_mcontext.regs[rm];
        bool negative = false;
        uint64_t n;
        if (option == 2)
            n = uint32_t(v);
        else if (option == 3)
            n = v;
        else if (option == 6) {
            int64_t signed_value = int32_t(v);
            negative = signed_value < 0;
            n = negative ? uint64_t(0) - uint64_t(signed_value) : uint64_t(signed_value);
        } else if (option == 7) {
            negative = (v >> 63) != 0;
            n = negative ? uint64_t(0) - v : v;
        } else
            return false;
        if (n > (UINT64_MAX >> shift))
            return false;
        n <<= shift;
        if (negative) {
            if (origin < n)
                return false;
            load.address = origin - n;
        } else {
            if (origin > UINTPTR_MAX - n)
                return false;
            load.address = origin + n;
        }
        return load.address == fault && (load.address & 4095) + load.bytes <= 4096;
    } else if ((ins & 0x3a400000) == 0x28400000) {
        load.vector = (ins & (1u << 26)) != 0;
        load.count = 2;
        load.second = (ins >> 10) & 31;
        mode = (ins >> 23) & 3;
        if (mode == 0 || load.destination == load.second)
            return false;
        if (load.vector) {
            if (size == 3)
                return false;
            load.bytes = 4u << size;
        } else {
            if (size != 0 && size != 2)
                return false;
            load.bytes = size == 2 ? 8 : 4;
        }
        int v = int((ins >> 15) & 127);
        if (v & 64)
            v -= 128;
        offset = int64_t(v) * load.bytes;
        load.writeback = mode != 2;
    } else
        return false;
    if (load.writeback && !load.vector && load.base != 31 &&
        (load.base == load.destination || (load.count == 2 && load.base == load.second)))
        return false;
    if (!adjust(origin, offset, load.updated))
        return false;
    load.address = load.writeback && mode == 1 ? origin : load.updated;
    return load.address == fault && (load.address & 4095) + load.bytes * load.count <= 4096;
}
inline unsigned char* vector_register(ucontext_t& context, unsigned reg) {
    auto* bytes = reinterpret_cast<unsigned char*>(context.uc_mcontext.__reserved);
    size_t at = 0;
    while (at + 8 <= sizeof context.uc_mcontext.__reserved) {
        uint32_t magic, size;
        std::memcpy(&magic, bytes + at, 4);
        std::memcpy(&size, bytes + at + 4, 4);
        if (!magic && !size)
            return nullptr;
        if (size < 16 || size % 16 || size > sizeof context.uc_mcontext.__reserved - at)
            return nullptr;
        if (magic == 0x46508001) {
            if (size < 528)
                return nullptr;
            return bytes + at + 16 + reg * 16;
        }
        at += size;
    }
    return nullptr;
}
template <class Decode>
inline bool execute(void* raw, uintptr_t fault, uintptr_t page, uint64_t version, Decode decode) {
    if (!entries || !enabled.load(std::memory_order_acquire))
        return false;
    auto& context = *static_cast<ucontext_t*>(raw);
    const auto pc = uintptr_t(context.uc_mcontext.pc);
    if (pc < module_begin || pc > module_end - 4 || pc % 4)
        return false;
    Load load;
    const auto instruction = *reinterpret_cast<const uint32_t*>(pc);
    if (!identify(instruction, context, fault, load) || (load.address & ~uintptr_t(4095)) != page)
        return false;
    if (load.vector && (!vector_register(context, load.destination) ||
                        (load.count == 2 && !vector_register(context, load.second))))
        return false;
    while (gate.test_and_set(std::memory_order_acquire))
        syscall(SYS_sched_yield);
    Entry* entry = nullptr;
    for (unsigned i = 0; i < 64; ++i)
        if (entries[i].address == page && entries[i].version == version) {
            entry = entries + i;
            break;
        }
    if (!entry) {
        entry = entries + cursor++ % 64;
        if (!decode(entry->bytes)) {
            gate.clear(std::memory_order_release);
            return false;
        }
        entry->address = page;
        entry->version = version;
        decodes.fetch_add(1, std::memory_order_relaxed);
    }
    unsigned char values[32]{};
    std::memcpy(values, entry->bytes + (load.address - page), load.bytes * load.count);
    gate.clear(std::memory_order_release);
    for (unsigned i = 0; i < load.count; ++i) {
        const auto dest = i ? load.second : load.destination;
        if (load.vector) {
            auto* target = vector_register(context, dest);
            std::memset(target, 0, 16);
            std::memcpy(target, values + i * load.bytes, load.bytes);
        } else if (dest != 31) {
            uint64_t value = 0;
            std::memcpy(&value, values + i * load.bytes, load.bytes);
            context.uc_mcontext.regs[dest] = value;
        }
    }
    if (load.writeback) {
        if (load.base == 31)
            context.uc_mcontext.sp = load.updated;
        else
            context.uc_mcontext.regs[load.base] = load.updated;
    }
    context.uc_mcontext.pc = pc + 4;
    reads.fetch_add(1, std::memory_order_relaxed);
    return true;
}
}
