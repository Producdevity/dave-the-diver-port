#pragma once
#include "memory/refault_policy.h"
#include "memory/compressed_hints.h"
#include "memory/compressed_reads.h"
#include "memory/page_faults.h"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <new>
#include <pthread.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <type_traits>
#include <unistd.h>
namespace CompressedPages {
template <class Codec, class = void> struct StrongestCodec {
    static unsigned char get() { return 1; }
};
template <class Codec> struct StrongestCodec<Codec, std::void_t<decltype(Codec::strongest())>> {
    static unsigned char get() { return Codec::strongest(); }
};
struct NoRestoreScope {
    explicit NoRestoreScope(unsigned) {}
    void begin_decode() {}
    void end_decode() {}
};

// Page owners must identify pointer-free storage and forward mapping changes.
template <class Codec, class RestoreScope = NoRestoreScope, size_t MaxPages = 32768> struct Store {
    struct Page {
        uintptr_t address{};
        std::atomic<unsigned> state{0};
        unsigned offset{};
        unsigned short length{};
        unsigned char codec{};
        bool cold_checked{};
        int protection = PROT_READ | PROT_WRITE;
        uint64_t restored_ns{};
        uint64_t compressed_ns{};
        uint64_t version{};
        uint64_t tags[8]{};
    };
    inline static Page* pages;
    // Sorted copy of pages[].address: lower() touches 8-byte instead of sizeof(Page) strides.
    inline static uintptr_t* page_addresses;
    inline static unsigned* references;
    inline static unsigned* order;
    inline static char* payload;
    static_assert(MaxPages && MaxPages <= UINT32_MAX / 4096);
    static constexpr size_t page_limit = MaxPages;
    inline static CompressedHints<MaxPages> compressed_hints;
    inline static size_t count, capacity, used, live_encoded, payload_pages;
    inline static std::atomic<size_t> constructed_count{0};
    inline static std::atomic<uintptr_t> first_address{0}, last_address{0};
    inline static int memory_fd = -1;
    inline static bool (*eligible)(uintptr_t);
    inline static bool deferred_protection = false;
    inline static std::atomic<uint64_t> fault_restores{0};
    inline static RefaultPolicy refault_policy;
    inline static bool (*demand_restore_allowed)();
    struct DecodedPage {
        uintptr_t address{};
        uint64_t generation{};
        size_t index{};
        char bytes[4096]{};
    };
    // A collection revisits pages in heap-graph order; a small cache decodes each page many times.
    static constexpr size_t decoded_capacity = 16384, decoded_slots = 2 * decoded_capacity;
    using DecodedArray = DecodedPage[decoded_capacity];
    static DecodedArray& map_decoded() {
        void* memory = mmap(nullptr, sizeof(DecodedArray), PROT_READ | PROT_WRITE,
                            MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (memory == MAP_FAILED)
            std::abort();
        return *static_cast<DecodedArray*>(memory);
    }
    inline static DecodedArray& decoded_pages = map_decoded();
    inline static ReadSnapshot<decoded_capacity> read_snapshot;
    inline static uint16_t decoded_index[decoded_slots]{};
    inline static uint64_t generation{};
    inline static unsigned next_decoded{};
    // Entries in use per collection; the owner lowers it under memory pressure.
    inline static std::atomic<size_t> decoded_limit{decoded_capacity};
    inline static size_t pass_limit = decoded_capacity;
    inline static size_t decoded_populated{};
    inline static std::atomic<uint64_t> decodes{0};
    // Collections touch runs of adjacent pages; a multiplicative hash keeps probe chains short.
    static unsigned decoded_hash(uintptr_t address) {
        static_assert((decoded_slots & (decoded_slots - 1)) == 0);
        return static_cast<unsigned>(((address >> 12) * 0x9E3779B97F4A7C15ULL) >> (64 - __builtin_ctzll(decoded_slots)));
    }
    static DecodedPage* find_decoded(uintptr_t address) {
        auto slot = decoded_hash(address);
        while (decoded_index[slot]) {
            auto* entry = decoded_pages + decoded_index[slot] - 1;
            if (entry->address == address)
                return entry;
            slot = (slot + 1) & (decoded_slots - 1);
        }
        return nullptr;
    }
    static void forget_decoded(uintptr_t address) {
        auto hole = decoded_hash(address);
        while (decoded_index[hole] && decoded_pages[decoded_index[hole] - 1].address != address)
            hole = (hole + 1) & (decoded_slots - 1);
        if (!decoded_index[hole])
            return;
        for (auto slot = (hole + 1) & (decoded_slots - 1); decoded_index[slot];
             slot = (slot + 1) & (decoded_slots - 1)) {
            const auto home = decoded_hash(decoded_pages[decoded_index[slot] - 1].address);
            if (((slot - home) & (decoded_slots - 1)) >= ((slot - hole) & (decoded_slots - 1))) {
                decoded_index[hole] = decoded_index[slot];
                hole = slot;
            }
        }
        decoded_index[hole] = 0;
    }
    static void remember_decoded(DecodedPage* entry) {
        auto slot = decoded_hash(entry->address);
        while (decoded_index[slot])
            slot = (slot + 1) & (decoded_slots - 1);
        decoded_index[slot] = static_cast<uint16_t>(entry - decoded_pages + 1);
    }

    static void apply_tags(const Page& page, char* bytes) {
        for (unsigned i = 0; i < 8; ++i) {
            auto bits = page.tags[i];
            while (bits) {
                const unsigned bit = __builtin_ctzll(bits);
                bytes[(i * 64 + bit) * 8] ^= 1;
                bits &= bits - 1;
            }
        }
    }
    static void clear_tags(Page& page) {
        std::memset(page.tags, 0, sizeof page.tags);
    }
    inline static std::atomic<uint64_t> tagged_word_writes{0};
    static bool read_cached_word(uintptr_t address, uint64_t& value) {
        if (!active.load(std::memory_order_acquire))
            return false;
        const uintptr_t block = address & ~uintptr_t(4095);
        if (block < first_address.load(std::memory_order_acquire) ||
            block > last_address.load(std::memory_order_acquire))
            return false;
        if (address - block > 4088 || !compressed_hints.possible(block))
            return false;
        if (read_snapshot.read(address, value))
            return true;
        ReadGuard lock;
        auto* decoded = find_decoded(block);
        const size_t i = decoded && decoded->index < count && pages[decoded->index].address == block
                             ? decoded->index
                             : lower(block);
        if (i == count || pages[i].address != block || pages[i].state.load() != 1 ||
            !(pages[i].protection & PROT_READ) || address - block > 4088)
            return false;
        if (!decoded || decoded->generation != pages[i].version) {
            if (!decoded) {
                decoded = &decoded_pages[next_decoded++ % pass_limit];
                forget_decoded(decoded->address);
                decoded_populated = std::min(pass_limit, decoded_populated + 1);
            } else
                forget_decoded(block);
            read_snapshot.retire(unsigned(decoded - decoded_pages));
            const auto& page = pages[i];
            if (Codec::decode(payload + page.offset, decoded->bytes, page.length, 4096, page.codec) != 4096)
                fail();
            decodes.fetch_add(1, std::memory_order_relaxed);
            apply_tags(page, decoded->bytes);
            decoded->address = block;
            decoded->generation = page.version;
            decoded->index = i;
            remember_decoded(decoded);
        }
        decoded->index = i;
        std::memcpy(&value, decoded->bytes + (address - block), sizeof value);
        read_snapshot.publish(address, unsigned(decoded - decoded_pages), decoded_pages[0].bytes, sizeof(DecodedPage));
        return true;
    }

    inline static std::atomic<uint64_t> encoded_word_writes{0};
    static bool write_cached_word(uintptr_t address, uint64_t value) {
        if (!active.load(std::memory_order_acquire) || (address & 7))
            return false;
        const auto block = address & ~uintptr_t(4095);
        if (block < first_address.load(std::memory_order_acquire) ||
            block > last_address.load(std::memory_order_acquire) || !compressed_hints.possible(block))
            return false;
        ReadGuard lock;
        auto* cached = find_decoded(block);
        const size_t index = cached && cached->index < count && pages[cached->index].address == block
                                 ? cached->index
                                 : lower(block);
        if (index == count || pages[index].address != block || pages[index].state.load() != 1 ||
            pages[index].protection != (PROT_READ | PROT_WRITE) || address - block > 4088)
            return false;
        auto& page = pages[index];
        char decoded[4096], packed[4160], verified[4096];
        if (cached && cached->generation != page.version) {
            read_snapshot.retire(unsigned(cached - decoded_pages));
            cached = nullptr;
        }
        if (!cached) {
            if (Codec::decode(payload + page.offset, decoded, page.length, 4096, page.codec) != 4096)
                fail();
            apply_tags(page, decoded);
        }
        uint64_t previous;
        std::memcpy(&previous, (cached ? cached->bytes : decoded) + address - block, 8);
        if (previous == value)
            return true;
        // The slot's bytes or the page's version change below.
        if (cached)
            read_snapshot.retire(unsigned(cached - decoded_pages));
        if (!((previous ^ value) & ~uint64_t(1))) {
            const auto word = (address - block) / 8;
            page.tags[word / 64] ^= uint64_t(1) << (word % 64);
            page.cold_checked = false;
            if (cached) {
                std::memcpy(cached->bytes + address - block, &value, 8);
                // Liveness marks every object header; keep its page readable without a lock.
                read_snapshot.publish(address, unsigned(cached - decoded_pages), decoded_pages[0].bytes,
                                      sizeof(DecodedPage));
            }
            ++tagged_word_writes;
            return true;
        }
        if (cached)
            std::memcpy(decoded, cached->bytes, 4096);
        std::memcpy(decoded + address - block, &value, 8);
        unsigned char codec = 0;
        const int length = Codec::compress(decoded, packed, 4096, sizeof packed, false, codec);
        if (length <= 0 || Codec::decode(packed, verified, length, 4096, codec) != 4096 ||
            std::memcmp(decoded, verified, 4096))
            fail();
        if (length > 3584) {
            restore(page);
            std::memcpy(reinterpret_cast<void*>(address), &value, 8);
            page.version = ++generation;
            ++encoded_word_writes;
            return true;
        }
        if (used + size_t(length) > capacity)
            compact_locked();
        if (used + size_t(length) > capacity)
            fail();
        std::memcpy(payload + used, packed, length);
        reference_payload(used, length);
        unreference(page);
        page.offset = used;
        page.length = length;
        page.codec = codec;
        clear_tags(page);
        page.cold_checked = false;
        used += length;
        page.version = ++generation;
        ++encoded_word_writes;
        return true;
    }
    // Conservative collectors must not retain decoded pointer words between collections.
    static void clear_cached_words() {
        Guard lock;
        // Releasing the touched span also zeroes it, so no decoded pointer words survive.
        if (decoded_populated &&
            syscall(SYS_madvise, decoded_pages, (decoded_populated * sizeof(DecodedPage) + 4095) & ~size_t(4095),
                    MADV_DONTNEED))
            fail();
        std::memset(decoded_index, 0, sizeof decoded_index);
        read_snapshot.clear();
        next_decoded = 0;
        decoded_populated = 0;
        pass_limit = std::clamp<size_t>(decoded_limit.load(std::memory_order_relaxed), 1, decoded_capacity);
    }
    inline static struct sigaction previous;
    inline static std::atomic_flag gate = ATOMIC_FLAG_INIT;
    inline static std::atomic<bool> active{false};
    // Records the failing check and store, using only async-signal-safe calls.
    [[noreturn]] static void fail(unsigned line = __builtin_LINE()) {
        char text[96] = "Compressed page store failure line=";
        size_t n = sizeof("Compressed page store failure line=") - 1;
        auto append = [&](size_t value) {
            char digits[24];
            size_t count = 0;
            do
                digits[count++] = char('0' + value % 10);
            while ((value /= 10) && count < sizeof digits);
            while (count && n < sizeof text - 1)
                text[n++] = digits[--count];
        };
        append(line);
        for (const char* c = " pages="; *c && n < sizeof text - 1; ++c)
            text[n++] = *c;
        append(MaxPages);
        text[n++] = '\n';
        (void)write(2, text, n);
        _exit(95);
    }
    struct Guard {
        sigset_t old;
        Guard() {
            sigset_t all;
            sigfillset(&all);
            if (pthread_sigmask(SIG_SETMASK, &all, &old))
                fail();
            while (gate.test_and_set(std::memory_order_acquire))
                syscall(SYS_sched_yield);
            read_snapshot.invalidate();
        }
        ~Guard() {
            gate.clear(std::memory_order_release);
            if (pthread_sigmask(SIG_SETMASK, &old, nullptr))
                fail();
        }
    };
    // Cached word reads and writes run only on collector threads or with the world stopped, and
    // touch no compressed page while holding the gate, so no signal handler can need it meanwhile.
    // Holders retire every decoded slot whose bytes or page version they change; other changes take Guard.
    struct ReadGuard {
        ReadGuard() {
            while (gate.test_and_set(std::memory_order_acquire))
                syscall(SYS_sched_yield);
        }
        ~ReadGuard() { gate.clear(std::memory_order_release); }
    };
    static size_t lower(uintptr_t address) {
        size_t a = 0, b = count;
        while (a < b) {
            size_t m = a + (b - a) / 2;
            if (page_addresses[m] < address)
                a = m + 1;
            else
                b = m;
        }
        return a;
    }
    static void reference_payload(size_t offset, size_t length) {
        live_encoded += length;
        for (size_t j = offset / 4096; j <= (offset + length - 1) / 4096; ++j)
            if (!references[j]++)
                ++payload_pages;
    }
    static size_t fragmentation_bytes_locked() {
        return payload_pages * 4096 - ((live_encoded + 4095) & ~size_t(4095));
    }
    static bool compact_if_fragmented_locked(size_t minimum) {
        if (fragmentation_bytes_locked() < minimum)
            return false;
        compact_locked();
        return true;
    }
    static void unreference(Page& page) {
        if (live_encoded < page.length)
            fail();
        live_encoded -= page.length;
        size_t first = page.offset / 4096, last = (page.offset + page.length - 1) / 4096;
        for (size_t j = first; j <= last; ++j) {
            if (!references[j])
                fail();
            if (!--references[j]) {
                if (!payload_pages-- || syscall(SYS_madvise, payload + j * 4096, 4096, MADV_DONTNEED))
                    fail();
            }
        }
    }
    // Restores run under the store gate, so one decode buffer suffices.
    alignas(4096) inline static char restore_buffer[4096];
    static void restore(Page& page, unsigned origin = 2) {
        if (page.state.load(std::memory_order_acquire) != 1)
            return;
        RestoreScope cost(origin);
        cost.begin_decode();
        if (Codec::decode(payload + page.offset, restore_buffer, page.length, 4096, page.codec) != 4096)
            fail();
        apply_tags(page, restore_buffer);
        cost.end_decode();
        // Filling the still-inaccessible page keeps it in its original mapping, so the
        // later mprotect merges it back instead of leaving one mapping per restored page.
        if (syscall(SYS_pwrite64, memory_fd, restore_buffer, 4096, page.address) != 4096 ||
            syscall(SYS_mprotect, reinterpret_cast<void*>(page.address), 4096, page.protection))
            fail();
        unreference(page);
        clear_tags(page);
        page.restored_ns = monotonic_ns();
        if (origin == 1 && (!demand_restore_allowed || demand_restore_allowed()))
            refault_policy.demand_fault(page.address, page.compressed_ns, page.restored_ns);
        page.state.store(0, std::memory_order_release);
        if (!compressed_hints.remove(page.address))
            fail();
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
        bool owned = false;
        if (active.load(std::memory_order_acquire) && PageFaults::protection(info)) {
            Guard lock;
            uintptr_t address = reinterpret_cast<uintptr_t>(info->si_addr) & ~uintptr_t(4095);
            size_t i = lower(address);
            if (i < count && pages[i].address == address) {
                auto& page = pages[i];
                if (page.state.load() == 1) {
                    restore(page, 1);
                    ++fault_restores;
                    owned = true;
                } else if (page.protection == (PROT_READ | PROT_WRITE))
                    owned = true;
            }
        }
        if (!owned)
            chain(signal, info, context);
    }
    static bool install(const uintptr_t* addresses, size_t n, bool (*valid)(uintptr_t), uint64_t restored = 0) {
        if (active.load() || !addresses || !valid || !n || n > page_limit || sysconf(_SC_PAGESIZE) != 4096)
            return false;
        for (size_t i = 0; i < n; ++i)
            if (!addresses[i] || addresses[i] % 4096 || (i && addresses[i] <= addresses[i - 1]))
                return false;
        compressed_hints.clear();
        capacity = page_limit * 4096;
        count = n;
        used = live_encoded = payload_pages = 0;
        eligible = valid;
        pages = static_cast<Page*>(mmap(nullptr, page_limit * sizeof(Page), PROT_READ | PROT_WRITE,
                                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        page_addresses = static_cast<uintptr_t*>(mmap(nullptr, page_limit * sizeof(uintptr_t),
                                                      PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        references = static_cast<unsigned*>(mmap(nullptr, page_limit * sizeof(unsigned),
                                                 PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        order = static_cast<unsigned*>(mmap(nullptr, page_limit * sizeof(unsigned), PROT_READ | PROT_WRITE,
                                            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        payload = static_cast<char*>(mmap(nullptr, capacity, PROT_READ | PROT_WRITE,
                                          MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
        if (pages == MAP_FAILED || page_addresses == MAP_FAILED || references == MAP_FAILED || order == MAP_FAILED ||
            payload == MAP_FAILED)
            return false;
        for (size_t i = 0; i < n; ++i) {
            new (pages + i) Page();
            pages[i].address = page_addresses[i] = addresses[i];
            pages[i].protection = PROT_NONE;
            pages[i].restored_ns = restored;
        }
        auto maps = std::fopen("/proc/self/maps", "r");
        if (!maps)
            return false;
        char line[512], permissions[5];
        unsigned long first, last;
        size_t cursor = 0;
        while (cursor < n && std::fgets(line, sizeof line, maps)) {
            if (std::sscanf(line, "%lx-%lx %4s", &first, &last, permissions) != 3 || first >= last)
                continue;
            while (cursor < n && pages[cursor].address < first)
                ++cursor;
            const int protection = (permissions[0] == 'r' ? PROT_READ : 0) |
                                   (permissions[1] == 'w' ? PROT_WRITE : 0) |
                                   (permissions[2] == 'x' ? PROT_EXEC : 0);
            while (cursor < n && pages[cursor].address < last)
                pages[cursor++].protection = protection;
        }
        std::fclose(maps);
        memory_fd = open("/proc/self/mem", O_RDWR | O_CLOEXEC);
        if (memory_fd < 0)
            return false;
        struct sigaction action{};
        action.sa_sigaction = fault;
        action.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigfillset(&action.sa_mask);
        if (sigaction(SIGSEGV, &action, &previous))
            return false;
        first_address.store(addresses[0], std::memory_order_release);
        last_address.store(addresses[n - 1], std::memory_order_release);
        constructed_count.store(n, std::memory_order_release);
        active.store(true, std::memory_order_release);
        return true;
    }
    static bool extend(const uintptr_t* addresses, size_t n, size_t& added, uint64_t restored = 0) {
        added = 0;
        if (!addresses || n > page_limit)
            return false;
        for (size_t i = 0; i < n; ++i)
            if (!addresses[i] || addresses[i] % 4096 || (i && addresses[i] <= addresses[i - 1]))
                return false;
        Guard lock;
        if (!active.load())
            return false;
        size_t old_cursor = 0, missing = 0;
        for (size_t i = 0; i < n; ++i) {
            while (old_cursor < count && pages[old_cursor].address < addresses[i])
                ++old_cursor;
            if (old_cursor == count || pages[old_cursor].address != addresses[i])
                ++missing;
        }
        if (missing > page_limit - count)
            return false;
        const size_t final_count = count + missing;
        for (size_t i = count; i < final_count; ++i)
            new (pages + i) Page();
        size_t old = count, incoming = n, destination = final_count;
        auto copy = [&](size_t to, size_t from) {
            if (to == from)
                return;
            auto& a = pages[to];
            auto& b = pages[from];
            a.address = page_addresses[to] = b.address;
            a.offset = b.offset;
            a.length = b.length;
            a.codec = b.codec;
            a.cold_checked = b.cold_checked;
            a.protection = b.protection;
            a.restored_ns = b.restored_ns;
            a.compressed_ns = b.compressed_ns;
            a.version = b.version;
            std::memcpy(a.tags, b.tags, sizeof a.tags);
            a.state.store(b.state.load(std::memory_order_relaxed), std::memory_order_relaxed);
        };
        while (old || incoming) {
            if (old && (!incoming || pages[old - 1].address > addresses[incoming - 1])) {
                copy(--destination, --old);
            } else if (old && incoming && pages[old - 1].address == addresses[incoming - 1]) {
                copy(--destination, --old);
                --incoming;
            } else {
                auto& page = pages[--destination];
                page.address = page_addresses[destination] = addresses[--incoming];
                page.offset = 0;
                page.length = 0;
                page.codec = 0;
                page.cold_checked = false;
                page.protection = PROT_READ | PROT_WRITE;
                page.restored_ns = restored;
                page.compressed_ns = 0;
                page.version = 0;
                clear_tags(page);
                page.state.store(0, std::memory_order_relaxed);
            }
        }
        if (destination)
            fail();
        count = final_count;
        first_address.store(pages[0].address, std::memory_order_release);
        last_address.store(pages[count - 1].address, std::memory_order_release);
        constructed_count.store(count, std::memory_order_release);
        added = missing;
        return true;
    }
    static void compact_locked() {
        size_t n = 0;
        for (size_t i = 0; i < count; ++i)
            if (pages[i].state.load() == 1)
                order[n++] = i;
        std::sort(order, order + n, [](unsigned a, unsigned b) { return pages[a].offset < pages[b].offset; });
        std::memset(references, 0, page_limit * sizeof(unsigned));
        live_encoded = payload_pages = 0;
        size_t destination = 0, old = (used + 4095) / 4096 * 4096;
        for (size_t i = 0; i < n; ++i) {
            auto& p = pages[order[i]];
            if (destination > p.offset)
                fail();
            std::memmove(payload + destination, payload + p.offset, p.length);
            p.offset = destination;
            reference_payload(destination, p.length);
            destination += p.length;
        }
        used = destination;
        size_t end = (used + 4095) / 4096 * 4096;
        if (end < old && syscall(SYS_madvise, payload + end, old - end, MADV_DONTNEED))
            fail();
    }
    static void configure_refault_policy(bool enabled, bool (*demand_allowed)() = nullptr) {
        Guard lock;
        refault_policy.configure(enabled);
        demand_restore_allowed = demand_allowed;
    }
    static void set_refault_pressure(bool pressure) {
        Guard lock;
        refault_policy.set_pressure(pressure);
    }
    static RefaultPolicy::Stats refault_stats() {
        Guard lock;
        return refault_policy.stats();
    }
    // A syscall is about to access [begin, end): the kernel returns EFAULT instead of faulting compressed
    // pages back in, so restore them and restart their cold interval to keep the worker off them meanwhile.
    static void pin(uintptr_t begin, uintptr_t end) {
        if (!active.load(std::memory_order_acquire) || begin >= end)
            return;
        Guard lock;
        const auto now = monotonic_ns();
        for (size_t i = lower(begin & ~uintptr_t(4095)); i < count && pages[i].address < end; ++i) {
            restore(pages[i]);
            pages[i].restored_ns = now;
        }
    }
    static bool compress(size_t i, uint64_t cold_ns = 0) {
        if (!active.load())
            return false;
        if (i < constructed_count.load(std::memory_order_acquire) &&
            pages[i].state.load(std::memory_order_acquire) != 0)
            return false;
        Guard lock;
        return compress_locked(i, cold_ns);
    }
    static bool compress_address(uintptr_t address, uint64_t cold_ns = 0) {
        if (!active.load())
            return false;
        Guard lock;
        const auto index = lower(address);
        if (index == count || pages[index].address != address)
            return false;
        return compress_locked(index, cold_ns);
    }
    static bool compress_locked(size_t i, uint64_t cold_ns) {
        if (i >= count)
            return false;
        auto& page = pages[i];
        if (page.state.load() != 0 || page.protection != (PROT_READ | PROT_WRITE) || !eligible(page.address))
            return false;
        if (!refault_policy.allow(page.address, monotonic_ns()))
            return false;
        if (cold_ns && page.restored_ns && monotonic_ns() - page.restored_ns < cold_ns)
            return false;
        unsigned char resident = 0;
        if (syscall(SYS_mincore, reinterpret_cast<void*>(page.address), 4096, &resident) || !(resident & 1))
            return false;
        char original[4096], packed[4160], decoded[4096];
        if (syscall(SYS_mprotect, reinterpret_cast<void*>(page.address), 4096, PROT_NONE))
            fail();
        if (syscall(SYS_pread64, memory_fd, original, 4096, page.address) != 4096)
            fail();
        if (!eligible(page.address)) {
            if (syscall(SYS_mprotect, reinterpret_cast<void*>(page.address), 4096, page.protection))
                fail();
            return false;
        }
        unsigned char codec = 0;
        int n = Codec::compress(original, packed, 4096, sizeof packed, cold_ns != 0, codec);
        if (n <= 0 || Codec::decode(packed, decoded, n, 4096, codec) != 4096 ||
            std::memcmp(original, decoded, 4096))
            fail();
        if (n > 3584) {
            if (syscall(SYS_mprotect, reinterpret_cast<void*>(page.address), 4096, page.protection))
                fail();
            return false;
        }
        if (used + size_t(n) > capacity)
            compact_locked();
        if (used + size_t(n) > capacity)
            fail();
        page.offset = used;
        page.length = n;
        page.codec = codec;
        std::memcpy(payload + used, packed, n);
        page.cold_checked = cold_ns != 0;
        reference_payload(used, n);
        used += n;
        page.version = ++generation;
        page.compressed_ns = monotonic_ns();
        if (!compressed_hints.add(page.address))
            fail();
        page.state.store(1, std::memory_order_release);
        if (syscall(SYS_madvise, reinterpret_cast<void*>(page.address), 4096, MADV_DONTNEED))
            fail();
        return true;
    }

    inline static std::atomic<uint64_t> upgraded_pages{0}, upgraded_bytes{0};
    static void reset_cold_checks() {
        Guard lock;
        for (size_t i = 0; i < count; ++i)
            pages[i].cold_checked = false;
    }
    static bool upgrade_cold(size_t i, uint64_t cold_ns) {
        if (!active.load() || !cold_ns)
            return false;
        Guard lock;
        if (i >= count)
            return false;
        auto& page = pages[i];
        if (page.state.load() != 1 || page.codec >= StrongestCodec<Codec>::get() || page.cold_checked ||
            !eligible(page.address) ||
            (page.restored_ns && monotonic_ns() - page.restored_ns < cold_ns))
            return false;
        char original[4096], packed[4160], verified[4096];
        if (Codec::decode(payload + page.offset, original, page.length, 4096, page.codec) != 4096)
            fail();
        unsigned char codec = 0;
        int n = Codec::compress(original, packed, 4096, sizeof packed, true, codec);
        if (n <= 0 || Codec::decode(packed, verified, n, 4096, codec) != 4096 ||
            std::memcmp(original, verified, 4096))
            fail();
        page.cold_checked = true;
        if (!codec || n + 64 > page.length)
            return false;
        if (used + size_t(n) > capacity)
            compact_locked();
        if (used + size_t(n) > capacity)
            fail();
        const unsigned next = used;
        const auto saved = page.length - n;
        std::memcpy(payload + next, packed, n);
        reference_payload(next, n);
        unreference(page);
        page.offset = next;
        page.length = n;
        page.codec = codec;
        used += n;
        upgraded_pages.fetch_add(1, std::memory_order_relaxed);
        upgraded_bytes.fetch_add(saved, std::memory_order_relaxed);
        return true;
    }

    struct RepackStep {
        size_t scanned{}, added{};
        bool completed{};
        double pause_ms{};
    };
    static uint64_t monotonic_ns() {
        struct timespec t;
        if (clock_gettime(CLOCK_MONOTONIC, &t))
            fail();
        return uint64_t(t.tv_sec) * 1000000000ULL + t.tv_nsec;
    }
    static RepackStep repack_step(size_t& cursor, size_t limit, uint64_t budget_ns) {
        RepackStep result;
        const auto started = monotonic_ns();
        if (!active.load() || cursor > count || !limit || !budget_ns)
            fail();
        while (cursor < count && result.scanned < limit) {
            if (result.scanned && monotonic_ns() - started >= budget_ns)
                break;
            result.added += compress(cursor++);
            ++result.scanned;
        }
        result.completed = cursor == count;
        result.pause_ms = double(monotonic_ns() - started) / 1000000.0;
        return result;
    }
    static intptr_t memory_operation(int operation, void* address, size_t length, int protection = 0,
                                     int flags = 0, int fd = -1, off_t offset = 0) {
        Guard lock;
        uintptr_t begin = reinterpret_cast<uintptr_t>(address), end = begin + length;
        if (end < begin) {
            errno = EINVAL;
            return -1;
        }
        size_t first = lower(begin & ~uintptr_t(4095));
        const bool aligned = !(begin & 4095) && length && end <= UINTPTR_MAX - 4095;
        const uintptr_t rounded = aligned ? (end + 4095) & ~uintptr_t(4095) : end;
        // Discarded pages need no decode: compressed ones are dropped instead of restored.
        const bool discard = aligned && operation == SYS_madvise && protection == MADV_DONTNEED;
        const bool destroys =
            operation == SYS_munmap || discard || (operation == SYS_mmap && (flags & MAP_FIXED));
        if (destroys && aligned) {
            intptr_t result;
            if (operation == SYS_munmap)
                result = syscall(SYS_munmap, address, length);
            else if (operation == SYS_madvise)
                result = syscall(SYS_madvise, address, length, protection);
            else
                result = syscall(SYS_mmap, address, length, protection, flags, fd, offset);
            // MADV_DONTNEED still discards every mapped page when it reports a hole as ENOMEM.
            if (result == -1 && !(discard && errno == ENOMEM))
                return result;
            for (size_t i = first; i < count && pages[i].address < rounded; ++i) {
                auto& page = pages[i];
                refault_policy.forget(page.address);
                page.compressed_ns = 0;
                if (page.state.load() == 1) {
                    if (operation == SYS_madvise &&
                        syscall(SYS_mprotect, reinterpret_cast<void*>(page.address), 4096, page.protection))
                        fail();
                    unreference(page);
                    clear_tags(page);
                    page.state.store(0, std::memory_order_release);
                    if (!compressed_hints.remove(page.address))
                        fail();
                }
                if (operation == SYS_munmap)
                    page.protection = 0;
                else if (operation == SYS_mmap)
                    page.protection = protection;
            }
            return result;
        }
        if (deferred_protection && operation == SYS_mprotect && aligned &&
            (protection == PROT_READ || protection == (PROT_READ | PROT_WRITE))) {
            size_t index = first;
            for (uintptr_t cursor = begin; cursor < rounded; cursor += 4096) {
                while (index < count && pages[index].address < cursor)
                    ++index;
                Page* page = index < count && pages[index].address == cursor ? &pages[index] : nullptr;
                if (page && page->state.load() == 1) {
                    unsigned char resident;
                    if (syscall(SYS_mincore, reinterpret_cast<void*>(cursor), 4096, &resident))
                        return -1;
                } else if (syscall(SYS_mprotect, reinterpret_cast<void*>(cursor), 4096, protection))
                    return -1;
                // Cached pages retain PROT_NONE until the original bytes are needed.
                if (page)
                    page->protection = protection;
            }
            return 0;
        }
        for (size_t i = first; i < count && pages[i].address < end; ++i)
            restore(pages[i]);
        intptr_t result;
        if (operation == SYS_mprotect)
            result = syscall(SYS_mprotect, address, length, protection);
        else if (operation == SYS_madvise)
            result = syscall(SYS_madvise, address, length, protection);
        else if (operation == SYS_munmap)
            result = syscall(SYS_munmap, address, length);
        else if (operation == SYS_mmap)
            result = syscall(SYS_mmap, address, length, protection, flags, fd, offset);
        else {
            errno = EINVAL;
            return -1;
        }
        if (result != -1 && operation == SYS_mmap) {
            begin = uintptr_t(result);
            end = begin + length;
            first = lower(begin & ~uintptr_t(4095));
        }
        if (result != -1)
            for (size_t i = first; i < count && pages[i].address < end; ++i) {
                if (operation == SYS_mmap || operation == SYS_munmap ||
                    (operation == SYS_madvise && protection == MADV_DONTNEED)) {
                    refault_policy.forget(pages[i].address);
                    pages[i].compressed_ns = 0;
                }
                if (operation == SYS_mprotect)
                    pages[i].protection = protection;
                else if (operation == SYS_munmap)
                    pages[i].protection = 0;
                else if (operation == SYS_mmap) {
                    pages[i].protection = protection;
                    clear_tags(pages[i]);
                }
            }
        return result;
    }
    static ssize_t saving() {
        Guard lock;
        size_t cold = 0, storage = 0;
        for (size_t i = 0; i < count; ++i) {
            cold += pages[i].state.load() == 1;
        }
        for (size_t i = 0; i < page_limit; ++i)
            storage += references[i] != 0;
        const size_t decoded_bytes = (decoded_populated * sizeof(DecodedPage) + 4095) & ~size_t(4095);
        return ssize_t(cold * 4096) -
               ssize_t(storage * 4096 + count * (sizeof(Page) + sizeof(uintptr_t) + 2 * sizeof(unsigned)) + decoded_bytes +
                       refault_policy.storage_bytes() + sizeof compressed_hints + sizeof read_snapshot);
    }
};
} // namespace CompressedPages
