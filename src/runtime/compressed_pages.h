#pragma once
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <new>
#include <pthread.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
namespace CompressedPages {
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
        int protection = PROT_READ | PROT_WRITE;
    };
    inline static Page *pages;
    inline static unsigned *references;
    inline static unsigned *order;
    inline static char *payload;
    static_assert(MaxPages && MaxPages <= UINT32_MAX / 4096);
    static constexpr size_t page_limit = MaxPages;
    inline static size_t count, capacity, used;
    inline static std::atomic<uintptr_t> first_address{0}, last_address{0};
    inline static int memory_fd = -1;
    inline static bool (*eligible)(uintptr_t);
    inline static bool deferred_protection = false;
    inline static std::atomic<uint64_t> fault_restores{0};
    struct DecodedPage {
        uintptr_t address{};
        uint64_t generation{};
        char bytes[4096]{};
    };
    inline static DecodedPage decoded_pages[4];
    inline static uint64_t generation{};
    inline static unsigned next_decoded{};
    inline static bool decoded_used{};

    static bool read_cached_word(uintptr_t address, uint64_t &value) {
        if (!active.load(std::memory_order_acquire))
            return false;
        const uintptr_t block = address & ~uintptr_t(4095);
        if (block < first_address.load(std::memory_order_acquire) ||
            block > last_address.load(std::memory_order_acquire))
            return false;
        Guard lock;
        const size_t i = lower(block);
        if (i == count || pages[i].address != block || pages[i].state.load() != 1 ||
            !(pages[i].protection & PROT_READ) || address - block > 4088)
            return false;
        DecodedPage *decoded = nullptr;
        for (auto &candidate : decoded_pages)
            if (candidate.address == block && candidate.generation == generation) {
                decoded = &candidate;
                break;
            }
        if (!decoded) {
            decoded = &decoded_pages[next_decoded++ % 4];
            const auto &page = pages[i];
            if (Codec::decode(payload + page.offset, decoded->bytes, page.length, 4096) != 4096)
                fail();
            decoded->address = block;
            decoded->generation = generation;
            decoded_used = true;
        }
        std::memcpy(&value, decoded->bytes + (address - block), sizeof value);
        return true;
    }
    // Conservative collectors must not retain decoded pointer words between collections.
    static void clear_cached_words() {
        Guard lock;
        std::memset(decoded_pages, 0, sizeof decoded_pages);
        next_decoded = 0;
        decoded_used = true;
    }
    inline static struct sigaction previous;
    inline static std::atomic_flag gate = ATOMIC_FLAG_INIT;
    inline static std::atomic<bool> active{false};
    [[noreturn]] static void fail() {
        const char s[] = "Compressed page store failure\n";
        write(2, s, sizeof(s) - 1);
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
        }
        ~Guard() {
            gate.clear(std::memory_order_release);
            if (pthread_sigmask(SIG_SETMASK, &old, nullptr))
                fail();
        }
    };
    static size_t lower(uintptr_t address) {
        size_t a = 0, b = count;
        while (a < b) {
            size_t m = a + (b - a) / 2;
            if (pages[m].address < address)
                a = m + 1;
            else
                b = m;
        }
        return a;
    }
    static void unreference(Page &page) {
        size_t first = page.offset / 4096, last = (page.offset + page.length - 1) / 4096;
        for (size_t j = first; j <= last; ++j) {
            if (!references[j])
                fail();
            if (!--references[j] && syscall(SYS_madvise, payload + j * 4096, 4096, MADV_DONTNEED))
                fail();
        }
    }
    static void restore(Page &page, unsigned origin = 2) {
        if (page.state.load(std::memory_order_acquire) != 1)
            return;
        RestoreScope cost(origin);
        void *scratch = reinterpret_cast<void *>(syscall(
            SYS_mmap, nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        if (scratch == MAP_FAILED)
            fail();
        cost.begin_decode();
        if (Codec::decode(payload + page.offset, static_cast<char *>(scratch), page.length, 4096) !=
            4096)
            fail();
        cost.end_decode();
        if (syscall(SYS_mprotect, scratch, 4096, page.protection))
            fail();
        void *moved = reinterpret_cast<void *>(syscall(SYS_mremap, scratch, 4096, 4096,
                                                       MREMAP_FIXED | MREMAP_MAYMOVE,
                                                       reinterpret_cast<void *>(page.address)));
        if (moved != reinterpret_cast<void *>(page.address))
            fail();
        unreference(page);
        page.state.store(0, std::memory_order_release);
    }
    static void chain(int signal, siginfo_t *info, void *context) {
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
    static void fault(int signal, siginfo_t *info, void *context) {
        bool owned = false;
        if (active.load(std::memory_order_acquire) && info->si_code == SEGV_ACCERR) {
            Guard lock;
            uintptr_t address = reinterpret_cast<uintptr_t>(info->si_addr) & ~uintptr_t(4095);
            size_t i = lower(address);
            if (i < count && pages[i].address == address) {
                auto &page = pages[i];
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
    static bool install(const uintptr_t *addresses, size_t n, bool (*valid)(uintptr_t)) {
        if (active.load() || !addresses || !valid || !n || n > page_limit ||
            sysconf(_SC_PAGESIZE) != 4096)
            return false;
        for (size_t i = 0; i < n; ++i)
            if (!addresses[i] || addresses[i] % 4096 || (i && addresses[i] <= addresses[i - 1]))
                return false;
        capacity = page_limit * 4096;
        count = n;
        eligible = valid;
        pages = static_cast<Page *>(mmap(nullptr, page_limit * sizeof(Page), PROT_READ | PROT_WRITE,
                                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        references = static_cast<unsigned *>(mmap(nullptr, page_limit * sizeof(unsigned),
                                                  PROT_READ | PROT_WRITE,
                                                  MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        order = static_cast<unsigned *>(mmap(nullptr, page_limit * sizeof(unsigned),
                                             PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS,
                                             -1, 0));
        payload = static_cast<char *>(
            mmap(nullptr, capacity, PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
        if (pages == MAP_FAILED || references == MAP_FAILED || order == MAP_FAILED ||
            payload == MAP_FAILED)
            return false;
        for (size_t i = 0; i < n; ++i) {
            new (pages + i) Page();
            pages[i].address = addresses[i];
        }
        memory_fd = open("/proc/self/mem", O_RDONLY | O_CLOEXEC);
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
        active.store(true, std::memory_order_release);
        return true;
    }
    static bool extend(const uintptr_t *addresses, size_t n, size_t &added) {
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
            auto &a = pages[to];
            auto &b = pages[from];
            a.address = b.address;
            a.offset = b.offset;
            a.length = b.length;
            a.protection = b.protection;
            a.state.store(b.state.load(std::memory_order_relaxed), std::memory_order_relaxed);
        };
        while (old || incoming) {
            if (old && (!incoming || pages[old - 1].address > addresses[incoming - 1])) {
                copy(--destination, --old);
            } else if (old && incoming && pages[old - 1].address == addresses[incoming - 1]) {
                copy(--destination, --old);
                --incoming;
            } else {
                auto &page = pages[--destination];
                page.address = addresses[--incoming];
                page.offset = 0;
                page.length = 0;
                page.protection = PROT_READ | PROT_WRITE;
                page.state.store(0, std::memory_order_relaxed);
            }
        }
        if (destination)
            fail();
        count = final_count;
        first_address.store(pages[0].address, std::memory_order_release);
        last_address.store(pages[count - 1].address, std::memory_order_release);
        added = missing;
        return true;
    }
    static void compact_locked() {
        size_t n = 0;
        for (size_t i = 0; i < count; ++i)
            if (pages[i].state.load() == 1)
                order[n++] = i;
        std::sort(order, order + n,
                  [](unsigned a, unsigned b) { return pages[a].offset < pages[b].offset; });
        std::memset(references, 0, page_limit * sizeof(unsigned));
        size_t destination = 0, old = (used + 4095) / 4096 * 4096;
        for (size_t i = 0; i < n; ++i) {
            auto &p = pages[order[i]];
            if (destination > p.offset)
                fail();
            std::memmove(payload + destination, payload + p.offset, p.length);
            p.offset = destination;
            for (size_t j = destination / 4096; j <= (destination + p.length - 1) / 4096; ++j)
                ++references[j];
            destination += p.length;
        }
        used = destination;
        size_t end = (used + 4095) / 4096 * 4096;
        if (end < old && syscall(SYS_madvise, payload + end, old - end, MADV_DONTNEED))
            fail();
    }
    static bool compress(size_t i) {
        if (!active.load())
            return false;
        Guard lock;
        if (i >= count)
            return false;
        auto &page = pages[i];
        if (page.state.load() != 0 || page.protection != (PROT_READ | PROT_WRITE) ||
            !eligible(page.address))
            return false;
        unsigned char resident = 0;
        if (syscall(SYS_mincore, reinterpret_cast<void *>(page.address), 4096, &resident) ||
            !(resident & 1))
            return false;
        char original[4096], packed[4160], decoded[4096];
        if (syscall(SYS_mprotect, reinterpret_cast<void *>(page.address), 4096, PROT_NONE))
            fail();
        if (syscall(SYS_pread64, memory_fd, original, 4096, page.address) != 4096)
            fail();
        if (!eligible(page.address)) {
            if (syscall(SYS_mprotect, reinterpret_cast<void *>(page.address), 4096,
                        page.protection))
                fail();
            return false;
        }
        int n = Codec::compress(original, packed, 4096, sizeof packed);
        if (n <= 0 || Codec::decode(packed, decoded, n, 4096) != 4096 ||
            std::memcmp(original, decoded, 4096))
            fail();
        if (n > 3584) {
            if (syscall(SYS_mprotect, reinterpret_cast<void *>(page.address), 4096,
                        page.protection))
                fail();
            return false;
        }
        if (used + size_t(n) > capacity)
            compact_locked();
        if (used + size_t(n) > capacity)
            fail();
        page.offset = used;
        page.length = n;
        std::memcpy(payload + used, packed, n);
        for (size_t j = used / 4096; j <= (used + n - 1) / 4096; ++j)
            ++references[j];
        used += n;
        ++generation;
        page.state.store(1, std::memory_order_release);
        void *replaced = reinterpret_cast<void *>(
            syscall(SYS_mmap, reinterpret_cast<void *>(page.address), 4096, PROT_NONE,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0));
        if (replaced != reinterpret_cast<void *>(page.address))
            fail();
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
    static RepackStep repack_step(size_t &cursor, size_t limit, uint64_t budget_ns) {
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
    static intptr_t memory_operation(int operation, void *address, size_t length,
                                     int protection = 0, int flags = 0, int fd = -1,
                                     off_t offset = 0) {
        Guard lock;
        uintptr_t begin = reinterpret_cast<uintptr_t>(address), end = begin + length;
        if (end < begin) {
            errno = EINVAL;
            return -1;
        }
        size_t first = lower(begin & ~uintptr_t(4095));
        const bool aligned = !(begin & 4095) && length && end <= UINTPTR_MAX - 4095;
        const uintptr_t rounded = aligned ? (end + 4095) & ~uintptr_t(4095) : end;
        bool cached_advice = aligned && operation == SYS_madvise && protection == MADV_DONTNEED;
        // Failed advice can still discard mapped pages before encountering a hole.
        if (cached_advice) {
            uintptr_t cursor = begin;
            for (size_t i = first; i < count && pages[i].address < rounded; ++i) {
                if (pages[i].address != cursor || pages[i].state.load() != 1) {
                    cached_advice = false;
                    break;
                }
                cursor += 4096;
            }
            cached_advice = cached_advice && cursor == rounded;
        }
        const bool destroys = operation == SYS_munmap || cached_advice ||
                              (operation == SYS_mmap && (flags & MAP_FIXED));
        if (destroys && aligned) {
            intptr_t result;
            if (operation == SYS_munmap)
                result = syscall(SYS_munmap, address, length);
            else if (operation == SYS_madvise)
                result = syscall(SYS_madvise, address, length, protection);
            else
                result = syscall(SYS_mmap, address, length, protection, flags, fd, offset);
            if (result == -1)
                return result;
            for (size_t i = first; i < count && pages[i].address < rounded; ++i) {
                auto &page = pages[i];
                if (page.state.load() == 1) {
                    if (operation == SYS_madvise &&
                        syscall(SYS_mprotect, reinterpret_cast<void *>(page.address), 4096,
                                page.protection))
                        fail();
                    unreference(page);
                    page.state.store(0, std::memory_order_release);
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
                Page *page = index < count && pages[index].address == cursor ? &pages[index] : nullptr;
                if (page && page->state.load() == 1) {
                    unsigned char resident;
                    if (syscall(SYS_mincore, reinterpret_cast<void *>(cursor), 4096, &resident))
                        return -1;
                } else if (syscall(SYS_mprotect, reinterpret_cast<void *>(cursor), 4096, protection))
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
                if (operation == SYS_mprotect)
                    pages[i].protection = protection;
                else if (operation == SYS_munmap)
                    pages[i].protection = 0;
                else if (operation == SYS_mmap)
                    pages[i].protection = protection;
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
        const size_t decoded_bytes = decoded_used ? (sizeof decoded_pages + 4095) & ~size_t(4095) : 0;
        return ssize_t(cold * 4096) -
               ssize_t(storage * 4096 + count * (sizeof(Page) + 2 * sizeof(unsigned)) + decoded_bytes);
    }
};
} // namespace CompressedPages
