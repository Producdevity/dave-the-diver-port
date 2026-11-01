#ifdef NDEBUG
#error assertions must be enabled
#endif
#include "compressed_pages.h"
#include "liveness_headers.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <sys/wait.h>
#include <thread>
#include <vector>

struct RunCodec {
    inline static unsigned cold_attempts;
    static int compress(const char *input, char *output, int size, int capacity, bool cold, unsigned char& codec) {
        cold_attempts += cold;
        codec = 0;
        if (capacity < size + 1)
            return -1;
        int at = 1;
        output[0] = 1;
        for (int i = 0; i < size;) {
            int run = 1;
            while (run < 255 && i + run < size && input[i + run] == input[i])
                ++run;
            if (at + 2 >= size) {
                output[0] = 0;
                std::memcpy(output + 1, input, size);
                return size + 1;
            }
            output[at++] = char(run);
            output[at++] = input[i];
            i += run;
        }
        return at;
    }
    static int decode(const char *input, char *output, int size, int capacity, unsigned char codec) {
        assert(codec == 0);
        if (size < 1)
            return -1;
        if (input[0] == 0) {
            if (size - 1 > capacity)
                return -1;
            std::memcpy(output, input + 1, size - 1);
            return size - 1;
        }
        if (input[0] != 1 || size % 2 != 1)
            return -1;
        int at = 0;
        for (int i = 1; i < size; i += 2) {
            unsigned run = static_cast<unsigned char>(input[i]);
            if (!run || run > unsigned(capacity - at))
                return -1;
            std::memset(output + at, input[i + 1], run);
            at += run;
        }
        return at;
    }
};
struct DecodeCounter {
    inline static std::atomic<unsigned> decoded{0};
    explicit DecodeCounter(unsigned) {}
    void begin_decode() { ++decoded; }
    void end_decode() {}
};
using Store = CompressedPages::Store<RunCodec, DecodeCounter>;
static bool owned = true;
static bool eligible(uintptr_t) { return owned; }
static bool observing_demand = true;
static bool demand_allowed() { return observing_demand; }

static char *allocate(size_t pages) {
    auto p = static_cast<char *>(
        mmap(nullptr, pages * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(p != MAP_FAILED);
    return p;
}
static void refault_admission() {
    char* allocation = allocate(3);
    char* data = allocation + 4096;
    std::memset(data, 0x5a, 8192);
    uintptr_t address = uintptr_t(data), addresses[]{address, address + 4096};
    assert(Store::install(addresses, 2, eligible));
    Store::configure_refault_policy(true, demand_allowed);
    assert(Store::compress(0) && Store::pages[0].compressed_ns);
    volatile unsigned char* demand = reinterpret_cast<unsigned char*>(data);
    assert(demand[0] == 0x5a);
    assert(Store::refault_stats().rapid_faults == 1);
    assert(!Store::compress(0) && !Store::compress_address(address));

    uintptr_t extended[]{uintptr_t(allocation), address, address + 4096};
    size_t added = 0;
    assert(Store::extend(extended, 3, added) && added == 1);
    auto index = Store::lower(address);
    assert(index == 1 && Store::pages[index].compressed_ns);
    assert(!Store::compress(index));
    Store::set_refault_pressure(true);
    assert(Store::compress_address(address));
    assert(demand[0] == 0x5a && Store::refault_stats().rapid_faults == 2);
    assert(!Store::compress(index, 5000000000ULL));
    Store::set_refault_pressure(false);
    assert(!Store::compress_address(address));
    assert(Store::refault_stats().pressure_bypasses >= 1);

    assert(Store::memory_operation(SYS_madvise, data, 4096, MADV_DONTNEED) == 0);
    assert(!Store::refault_stats().tracked && !Store::pages[index].compressed_ns);
    assert(demand[0] == 0);
    assert(Store::compress_address(address));
    assert(demand[0] == 0);
    assert(Store::memory_operation(SYS_mprotect, data, 4096, PROT_READ | PROT_WRITE) == 0);
    assert(!Store::compress_address(address));
    assert(Store::memory_operation(SYS_mmap, data, 4097, PROT_READ | PROT_WRITE,
                                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == intptr_t(data));
    assert(!Store::refault_stats().tracked && !Store::pages[index].compressed_ns);

    Store::configure_refault_policy(true);
    assert(demand[4096] == 0);
    assert(Store::compress_address(address + 4096));
    {
        Store::Guard lock;
        Store::restore(Store::pages[Store::lower(address + 4096)]);
    }
    assert(!Store::refault_stats().rapid_faults && !Store::refault_stats().tracked);
    assert(Store::compress_address(address + 4096));
    assert(demand[4096] == 0 && Store::refault_stats().rapid_faults == 1);
    Store::configure_refault_policy(true, demand_allowed);
    assert(Store::compress_address(address + 4096));
    observing_demand = false;
    assert(demand[4096] == 0 && !Store::refault_stats().rapid_faults);
    observing_demand = true;
    assert(Store::compress_address(address + 4096));
    assert(demand[4096] == 0 && Store::refault_stats().rapid_faults == 1);
    assert(sizeof(Store::Page) == 112);
}
static void cold_retry() {
    char* allocation = allocate(2);
    char* data = allocation + 4096;
    std::memset(data, 0, 4096);
    uintptr_t address = uintptr_t(data);
    assert(Store::install(&address, 1, eligible));
    assert(Store::compress(0));
    assert(!Store::upgrade_cold(0, 1));
    assert(RunCodec::cold_attempts == 1);
    uintptr_t addresses[] = {uintptr_t(allocation), address};
    size_t added = 0;
    assert(Store::extend(addresses, 2, added) && added == 1);
    const auto index = Store::lower(address);
    assert(index == 1);
    for (unsigned i = 0; i < 1000; ++i)
        assert(!Store::upgrade_cold(index, 1));
    assert(RunCodec::cold_attempts == 1);
    assert(Store::write_cached_word(address, 2));
    assert(!Store::upgrade_cold(index, 1));
    assert(RunCodec::cold_attempts == 2);
    assert(Store::write_cached_word(address, 3));
    assert(!Store::upgrade_cold(index, 1));
    assert(RunCodec::cold_attempts == 3);
    assert(*reinterpret_cast<uint64_t*>(data) == 3);
    Store::pages[index].restored_ns = 0;
    assert(Store::compress(index, 1));
    assert(RunCodec::cold_attempts == 4);
    assert(!Store::upgrade_cold(index, 1));
    assert(RunCodec::cold_attempts == 4);
    assert(*reinterpret_cast<uint64_t*>(data) == 3);
}
static void storage() {
    constexpr size_t count = 4;
    char *data = allocate(count);
    uintptr_t addresses[count];
    for (size_t i = 0; i < count; ++i) {
        addresses[i] = uintptr_t(data + i * 4096);
        for (size_t j = 0; j < 4096; ++j)
            data[i * 4096 + j] = char(j / 16);
    }
    assert(Store::install(addresses, count, eligible));
    for (unsigned round = 0; round < 24; ++round) {
        for (size_t i = 0; i < count; ++i) {
            assert(Store::compress(i));
            if (round < 23)
                assert(data[i * 4096 + 63] == 3);
        }
    }
    assert(Store::used > count * 4096);
    size_t storage_pages = 0;
    for (size_t i = 0; i < Store::page_limit; ++i)
        storage_pages += Store::references[i] != 0;
    auto expected =
        ssize_t(count * 4096) -
        ssize_t(storage_pages * 4096 + count * (sizeof(Store::Page) + sizeof(uintptr_t) + 2 * sizeof(unsigned)) +
                sizeof(Store::compressed_hints) + sizeof(Store::read_snapshot));
    assert(Store::saving() == expected);
    {
        Store::Guard guard;
        Store::compact_locked();
    }
    for (size_t i = count; i < Store::page_limit; ++i)
        assert(Store::references[i] == 0);
    for (size_t i = 0; i < count; ++i)
        for (size_t j = 0; j < 4096; ++j)
            assert(data[i * 4096 + j] == char(j / 16));
    for (size_t i = 0; i < Store::page_limit; ++i)
        assert(Store::references[i] == 0);
}

static void protection_fault(int, siginfo_t *, void *) { _exit(73); }
static void mappings() {
    constexpr size_t count = 64;
    char *data = allocate(count);
    uintptr_t addresses[count];
    for (size_t i = 0; i < count; ++i) {
        addresses[i] = uintptr_t(data + i * 4096);
        std::memset(data + i * 4096, char(i + 33), 4096);
    }
    struct sigaction previous{};
    previous.sa_sigaction = protection_fault;
    previous.sa_flags = SA_SIGINFO;
    sigemptyset(&previous.sa_mask);
    assert(!sigaction(SIGSEGV, &previous, nullptr));
    assert(Store::install(addresses, count, eligible));
    for (size_t i = 0; i < count; ++i)
        assert(Store::compress(i));
    auto decoded = DecodeCounter::decoded.load();
    assert(!Store::memory_operation(SYS_madvise, data, count * 4096, MADV_DONTNEED));
    assert(DecodeCounter::decoded == decoded);
    for (size_t i = 0; i < count * 4096; ++i)
        assert(data[i] == 0);
    for (size_t i = 0; i < 6; ++i)
        std::memset(data + i * 4096, char(i + 1), 4096);
    assert(Store::compress(2) && Store::compress(4));
    decoded = DecodeCounter::decoded.load();
    assert(!Store::memory_operation(SYS_madvise, data, 6 * 4096, MADV_DONTNEED));
    assert(DecodeCounter::decoded == decoded && Store::pages[2].state == 0 && Store::pages[4].state == 0);
    for (size_t i = 0; i < 6 * 4096; ++i)
        assert(data[i] == 0);
    std::memset(data, 79, 4096);
    assert(Store::compress(0));
    assert(Store::memory_operation(SYS_mmap, data, 4096, PROT_READ, MAP_PRIVATE | MAP_FIXED) == -1);
    assert(errno == EBADF && Store::pages[0].state == 1 && DecodeCounter::decoded == decoded);
    assert(data[0] == 79);
    assert(Store::compress(0));
    decoded = DecodeCounter::decoded;
    assert(!Store::memory_operation(SYS_munmap, data, 1));
    assert(Store::pages[0].protection == 0 && DecodeCounter::decoded == decoded);
    assert(Store::memory_operation(SYS_mmap, data, 4096, PROT_READ | PROT_WRITE,
                                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED) == intptr_t(data));
    assert(data[0] == 0);
    std::memset(data, 83, 4096);
    assert(Store::compress(0));
    assert(Store::memory_operation(SYS_mmap, data, 4096, PROT_READ | PROT_WRITE,
                                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED) == intptr_t(data));
    assert(data[0] == 0 && DecodeCounter::decoded == decoded);
    std::memset(data, 91, 4096);
    assert(Store::compress(0));
    assert(!Store::memory_operation(SYS_munmap, data + 4096, 4096));
    assert(Store::memory_operation(SYS_madvise, data, 8192, MADV_DONTNEED) == -1 &&
           errno == ENOMEM);
    assert(Store::pages[0].state == 0 && data[0] == 0);
    std::memset(data, 64, 4096);
    assert(Store::compress(0));
    decoded = DecodeCounter::decoded;
    assert(!Store::memory_operation(SYS_madvise, data, 1, MADV_DONTNEED));
    assert(DecodeCounter::decoded == decoded && data[0] == 0);
    std::memset(data, 71, 4096);
    assert(Store::compress(0));
    assert(Store::memory_operation(SYS_mprotect, data + 1, 4096, PROT_READ) == -1 &&
           errno == EINVAL);
    assert(data[0] == 71);
    assert(!Store::memory_operation(SYS_mprotect, data, 4096, PROT_READ));
    assert(!Store::compress(0));
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        data[0] = 9;
        _exit(90);
    }
    int status;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 73);
}

static volatile sig_atomic_t barrier_writes;
static void write_barrier(int, siginfo_t *info, void *) {
    ++barrier_writes;
    auto page = reinterpret_cast<void *>(uintptr_t(info->si_addr) & ~uintptr_t(4095));
    if (Store::memory_operation(SYS_mprotect, page, 4096, PROT_READ | PROT_WRITE))
        _exit(74);
}
static void deferred_barrier() {
    char *data = allocate(4);
    volatile char *access = data;
    uintptr_t addresses[4];
    for (size_t i = 0; i < 4; ++i) {
        addresses[i] = uintptr_t(data + i * 4096);
        std::memset(data + i * 4096, char(40 + i), 4096);
    }
    struct sigaction previous{};
    previous.sa_sigaction = write_barrier;
    previous.sa_flags = SA_SIGINFO;
    sigemptyset(&previous.sa_mask);
    assert(!sigaction(SIGSEGV, &previous, nullptr));
    assert(Store::install(addresses, 4, eligible));
    assert(Store::compress(0) && Store::compress(2));
    auto decoded = DecodeCounter::decoded.load();
    assert(!Store::memory_operation(SYS_mprotect, data, 4 * 4096, PROT_READ));
    assert(DecodeCounter::decoded == decoded && Store::pages[0].state == 1 &&
           Store::pages[2].state == 1);
    assert(access[0] == 40 && DecodeCounter::decoded == decoded + 1 && barrier_writes == 0);
    access[0] = 70;
    assert(barrier_writes == 1 && access[0] == 70);
    access[2 * 4096] = 72;
    assert(barrier_writes == 2 && DecodeCounter::decoded == decoded + 2 && access[2 * 4096] == 72);
    access[4096] = 71;
    assert(barrier_writes == 3 && access[4096] == 71);
    assert(!Store::memory_operation(SYS_mprotect, data, 4 * 4096, PROT_READ | PROT_WRITE));
    assert(Store::compress(0) && Store::compress(2));
    decoded = DecodeCounter::decoded.load();
    assert(!Store::memory_operation(SYS_mprotect, data, 4 * 4096, PROT_READ | PROT_WRITE));
    assert(DecodeCounter::decoded == decoded && Store::pages[0].state == 1 &&
           Store::pages[2].state == 1);
    assert(access[0] == 70 && access[2 * 4096] == 72 && barrier_writes == 3);
    assert(!Store::memory_operation(SYS_munmap, data + 4096, 4096));
    assert(Store::compress(0));
    decoded = DecodeCounter::decoded.load();
    assert(Store::memory_operation(SYS_mprotect, data, 4 * 4096, PROT_READ) == -1 && errno == ENOMEM);
    assert(Store::pages[0].state == 1 && Store::pages[0].protection == PROT_READ &&
           DecodeCounter::decoded == decoded);
    assert(access[0] == 70);
    access[0] = 80;
    assert(barrier_writes == 4 && access[0] == 80);
    assert(Store::memory_operation(SYS_mmap, data + 4096, 4096, PROT_READ | PROT_WRITE,
                                  MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1) == intptr_t(data + 4096));
    assert(!Store::memory_operation(SYS_munmap, data + 2 * 4096, 4096));
    assert(Store::compress(0) && Store::compress(3));
    decoded = DecodeCounter::decoded.load();
    assert(Store::memory_operation(SYS_mprotect, data, 4 * 4096, PROT_READ) == -1 && errno == ENOMEM);
    assert(Store::pages[0].protection == PROT_READ && Store::pages[1].protection == PROT_READ);
    assert(Store::pages[3].protection == (PROT_READ | PROT_WRITE) && DecodeCounter::decoded == decoded);
    access[4096] = 81;
    assert(barrier_writes == 5 && access[4096] == 81);
    access[3 * 4096] = 83;
    assert(barrier_writes == 5 && access[3 * 4096] == 83);
}

static void growth() {
    constexpr size_t count = 512;
    char *data = allocate(count);
    std::vector<uintptr_t> all, initial, middle;
    for (size_t i = 0; i < count; ++i) {
        std::memset(data + i * 4096, char(i % 91 + 33), 4096);
        all.push_back(uintptr_t(data + i * 4096));
        if (i % 4 == 2)
            initial.push_back(all.back());
        if (i % 2)
            middle.push_back(all.back());
    }
    assert(Store::install(initial.data(), initial.size(), eligible));
    for (size_t i = 0; i < initial.size(); ++i)
        assert(Store::compress(i));
    size_t added;
    uintptr_t wrong[] = {all[1], all[0]};
    assert(!Store::extend(wrong, 2, added) && added == 0);
    std::atomic<bool> running{true};
    std::vector<std::thread> readers;
    for (size_t k = 0; k < 4; ++k)
        readers.emplace_back([&, k] {
            while (running.load())
                for (size_t i = k; i < count; i += 4)
                    assert(data[i * 4096 + 137] == char(i % 91 + 33));
        });
    assert(Store::extend(middle.data(), middle.size(), added) && added == 256);
    assert(Store::extend(all.data(), all.size(), added) && added == 128);
    for (unsigned round = 0; round < 8; ++round) {
        for (size_t i = 0; i < count; ++i)
            Store::compress(i);
        {
            Store::Guard guard;
            Store::compact_locked();
        }
    }
    running = false;
    for (auto &reader : readers)
        reader.join();
    for (size_t i : {size_t(0), count - 1}) {
        if (Store::pages[i].state == 0)
            assert(Store::compress(i));
        uint64_t value = 0;
        const auto faults = Store::fault_restores.load();
        assert(Store::read_cached_word(all[i], value));
        assert(value == uint64_t(uint8_t(i % 91 + 33)) * 0x0101010101010101ULL);
        assert(Store::fault_restores == faults);
    }
    assert(Store::extend(all.data(), all.size(), added) && added == 0);
    for (size_t i = 0; i < count; ++i) {
        assert(Store::pages[i].address == all[i]);
        assert(data[i * 4096 + 137] == char(i % 91 + 33));
        data[i * 4096 + 101] = 7;
        Store::compress(i);
        assert(data[i * 4096 + 101] == 7);
    }
    std::vector<uintptr_t> overflow;
    for (size_t i = 0; i < Store::page_limit; ++i)
        overflow.push_back(all.back() + (i + 1) * 4096);
    assert(!Store::extend(overflow.data(), overflow.size(), added) && added == 0);
    owned = false;
    assert(!Store::compress(0));
}

static void expanded_growth() {
    using Expanded = CompressedPages::Store<RunCodec, DecodeCounter, 65536>;
    constexpr size_t initial = 32768, count = initial + 17;
    char* data = allocate(count);
    std::vector<uintptr_t> addresses;
    for (size_t i = 0; i < count; ++i)
        addresses.push_back(uintptr_t(data + i * 4096));
    assert(!Store::install(addresses.data(), count, eligible));
    Expanded::deferred_protection = Store::deferred_protection;
    assert(Expanded::install(addresses.data(), initial, eligible));
    std::memset(data, 41, 4096);
    assert(Expanded::compress(0));
    size_t added;
    assert(Expanded::extend(addresses.data(), count, added) && added == 17);
    for (size_t i : {initial, count - 1}) {
        std::memset(data + i * 4096, 73, 4096);
        assert(Expanded::compress(i));
        uint64_t value = 0;
        assert(Expanded::read_cached_word(addresses[i], value));
        assert(value == 0x4949494949494949ULL);
    }
    assert(data[137] == 41);
    for (size_t i : {initial, count - 1}) {
        assert(data[i * 4096 + 137] == 73);
        data[i * 4096 + 137] = 89;
        assert(Expanded::compress(i));
        assert(data[i * 4096 + 137] == 89);
    }
    std::vector<uintptr_t> overflow;
    for (size_t i = 0; i <= Expanded::page_limit; ++i)
        overflow.push_back(uintptr_t(data) + i * 4096);
    assert(!Expanded::extend(overflow.data(), overflow.size(), added) && added == 0);
    assert(Expanded::count == count && data[137] == 41);
}

static void cached_liveness() {
    char *data = allocate(2);
    std::memset(data, 0, 8192);
    auto object = reinterpret_cast<uintptr_t *>(data + 128);
    *object = 0x1020;
    uintptr_t addresses[] = {uintptr_t(data), uintptr_t(data + 4096)};
    assert(Store::install(addresses, 2, eligible));
    assert(Store::compress(0));
    uint64_t untouched = 0xabcdef;
    for (uintptr_t address : {uintptr_t(0), addresses[0] - 4096, addresses[1] + 4096,
                              UINTPTR_MAX - 4095})
        assert(!Store::read_cached_word(address, untouched) && untouched == 0xabcdef);
    auto read = [](uintptr_t address, uint64_t &value) {
        if (!Store::read_cached_word(address, value))
            return false;
        Store::clear_cached_words();
        return true;
    };
    unsigned flags = 0, classified = 0;
    auto properties = [&](uintptr_t klass) {
        assert(klass == 0x1020);
        ++classified;
        return flags;
    };
    using Visit = LivenessHeaders::Visit;
    assert(LivenessHeaders::classify(uintptr_t(object), read, properties) == Visit::terminal);
    assert(classified == 1 && Store::fault_restores == 0 && Store::pages[0].state == 1);
    for (flags = 1; flags <= 3; ++flags) {
        const auto faults = Store::fault_restores.load();
        assert(LivenessHeaders::classify(uintptr_t(object), read, properties) == Visit::restore);
        assert(Store::fault_restores == faults && Store::pages[0].state == 1);
        *object |= 1;
        assert(Store::fault_restores == faults + 1);
        assert(Store::compress(0));
        const auto calls = classified;
        assert(LivenessHeaders::classify(uintptr_t(object), read, properties) == Visit::visited);
        assert(classified == calls && Store::fault_restores == faults + 1);
        *object &= ~uintptr_t(1);
        assert(Store::compress(0));
    }
    const auto calls = classified;
    assert(LivenessHeaders::classify(uintptr_t(data + 4096), read, properties) == Visit::restore);
    assert(LivenessHeaders::classify(uintptr_t(data + 8192), read, properties) == Visit::restore);
    assert(classified == calls);
    for (const auto &page : Store::decoded_pages)
        for (char byte : page.bytes)
            assert(byte == 0);
}

static void cached_words() {
    char *data = allocate(2);
    std::memset(data, 0x2a, 4096);
    std::memset(data + 4096, 0x4b, 4096);
    uintptr_t addresses[] = {uintptr_t(data), uintptr_t(data + 4096)};
    assert(Store::install(addresses, 2, eligible));
    assert(Store::compress(0) && Store::compress(1));
    const auto saving = Store::saving();
    uint64_t value = 7;
    for (unsigned round = 0; round < 16; ++round) {
        assert(Store::read_cached_word(uintptr_t(data + 128), value));
        assert(value == 0x2a2a2a2a2a2a2a2aULL);
        assert(Store::read_cached_word(uintptr_t(data + 4096), value));
        assert(value == 0x4b4b4b4b4b4b4b4bULL);
    }
    assert(Store::fault_restores == 0 && Store::pages[0].state == 1);
    const auto cache_bytes = (2 * sizeof(Store::DecodedPage) + 4095) & ~size_t(4095);
    assert(Store::saving() == saving - ssize_t(cache_bytes));
    data[128] = 0x36;
    assert(Store::fault_restores == 1 && Store::compress(0));
    assert(Store::read_cached_word(uintptr_t(data + 128), value));
    assert(value == 0x2a2a2a2a2a2a2a36ULL);
    assert(!Store::read_cached_word(uintptr_t(data + 4093), value));
    assert(!Store::read_cached_word(uintptr_t(data + 8192), value));
    assert(Store::memory_operation(SYS_mprotect, data + 4096, 4096, PROT_READ) == 0);
    assert(Store::read_cached_word(uintptr_t(data + 4096), value) == Store::deferred_protection);
    assert(Store::memory_operation(SYS_mprotect, data + 4096, 4096, PROT_NONE) == 0);
    value = 7;
    assert(!Store::read_cached_word(uintptr_t(data + 4096), value) && value == 7);
    Store::clear_cached_words();
    for (const auto &page : Store::decoded_pages) {
        assert(page.address == 0 && page.generation == 0);
        for (char byte : page.bytes)
            assert(byte == 0);
    }
    assert(!Store::read_snapshot.read(uintptr_t(data + 128), value));
}

static void snapshot_words() {
    auto* data = allocate(2);
    std::memset(data, 0x2a, 8192);
    uintptr_t addresses[]{uintptr_t(data), uintptr_t(data + 4096)};
    assert(Store::install(addresses, 2, eligible));
    assert(Store::compress(0) && Store::compress(1));
    uint64_t value;
    for (size_t offset = 0; offset < 8192; offset += 8) {
        assert(Store::read_cached_word(uintptr_t(data + offset), value));
        assert(value == 0x2a2a2a2a2a2a2a2aULL);
    }
    assert(Store::read_cached_word(uintptr_t(data + 127), value));
    assert(value == 0x2a2a2a2a2a2a2a2aULL);
    assert(Store::write_cached_word(addresses[0], 0));
    assert(Store::read_cached_word(addresses[0], value) && value == 0);
    assert(Store::write_cached_word(addresses[0], 1));
    assert(Store::read_cached_word(addresses[0], value) && value == 1);
    assert(Store::read_cached_word(addresses[0] + 8, value) && value == 0x2a2a2a2a2a2a2a2aULL);
    assert(Store::write_cached_word(addresses[0], 0));
    std::atomic<unsigned> completed{0};
    std::atomic<bool> ready{false}, done{false};
    std::thread readers[4];
    for (auto& reader : readers)
        reader = std::thread([&] {
            while (!ready.load(std::memory_order_acquire)) {}
            do {
                const auto before = completed.load(std::memory_order_acquire);
                uint64_t observed;
                assert(Store::read_cached_word(addresses[0], observed));
                assert(observed >= before && observed <= 3000);
                assert(Store::read_cached_word(addresses[1], observed));
                assert(observed == 0x2a2a2a2a2a2a2a2aULL);
            } while (!done.load(std::memory_order_acquire));
        });
    ready.store(true, std::memory_order_release);
    for (unsigned i = 1; i <= 3000; ++i) {
        assert(Store::write_cached_word(addresses[0], i));
        completed.store(i, std::memory_order_release);
    }
    done.store(true, std::memory_order_release);
    for (auto& reader : readers)
        reader.join();
    assert(Store::read_cached_word(addresses[0], value) && value == 3000);
    {
        Store::Guard lock;
    }
    assert(!Store::read_snapshot.read(addresses[0], value));
    assert(Store::read_cached_word(addresses[0], value) && value == 3000);
    assert(!Store::memory_operation(SYS_madvise, data, 4096, MADV_DONTNEED));
    assert(!Store::read_cached_word(addresses[0], value));
    assert(data[0] == 0);
    assert(Store::compress(0));
    assert(Store::read_cached_word(addresses[0], value) && value == 0);
    assert(!Store::memory_operation(SYS_munmap, data, 8192));
    assert(!Store::read_cached_word(addresses[0], value));
    Store::clear_cached_words();
}

static void indexed_words() {
    constexpr size_t total = 256;
    auto* data = allocate(total);
    uintptr_t all[total], initial[total / 2];
    for (size_t i = 0; i < total; ++i) {
        std::memset(data + i * 4096, int(i % 251 + 1), 4096);
        all[i] = uintptr_t(data + i * 4096);
        if (i % 2)
            initial[i / 2] = all[i];
    }
    assert(Store::install(initial, total / 2, eligible));
    for (size_t i = 0; i < Store::count; ++i)
        assert(Store::compress(i));
    uint64_t value;
    for (size_t i = 0; i < total / 2; ++i)
        assert(Store::read_cached_word(initial[i] + 128, value));
    size_t added;
    assert(Store::extend(all, total, added) && added == total / 2);
    for (size_t i = 0; i < total; i += 2)
        assert(Store::compress(i));
    for (size_t round = 0; round < 16; ++round) {
        for (size_t step = 0; step < total; ++step) {
            const auto i = (step * 197 + round * 43) % total;
            assert(Store::read_cached_word(all[i] + 128, value));
            assert(value == uint64_t(i % 251 + 1) * 0x0101010101010101ULL);
        }
    }
    for (size_t i = 0; i < total; ++i) {
        assert(Store::write_cached_word(all[i] + 128, i + 0xabcdef));
        assert(Store::read_cached_word(all[i] + 128, value) && value == i + 0xabcdef);
    }
    Store::clear_cached_words();
    for (size_t i = 0; i < total; ++i)
        assert(Store::read_cached_word(all[i] + 128, value) && value == i + 0xabcdef);
    assert(Store::fault_restores == 0);
}

template <class Cache> static void check_membership() {
    typename Cache::Guard lock;
    size_t compressed = 0;
    for (size_t i = 0; i < Cache::count; ++i)
        if (Cache::pages[i].state.load() == 1) {
            ++compressed;
            assert(Cache::compressed_hints.possible(Cache::pages[i].address));
        }
    assert(Cache::compressed_hints.count() == compressed);
}

static void membership_collision() {
    using Hints = CompressedPages::CompressedHints<Store::page_limit>;
    auto memory = allocate(Hints::bucket_count * 2);
    uintptr_t first = uintptr_t(memory), second = 0;
    for (size_t i = 1; i < Hints::bucket_count * 2; ++i)
        if (Hints::bucket(first) == Hints::bucket(uintptr_t(memory + i * 4096))) {
            second = uintptr_t(memory + i * 4096);
            break;
        }
    assert(second);
    std::memset(reinterpret_cast<void*>(first), 0x35, 4096);
    std::memset(reinterpret_cast<void*>(second), 0x65, 4096);
    uintptr_t addresses[] = {first, second};
    assert(Store::install(addresses, 2, eligible));
    assert(Store::compress(0) && Store::compress(1));
    check_membership<Store>();
    assert(*reinterpret_cast<volatile unsigned char*>(first) == 0x35);
    assert(Store::compressed_hints.count() == 1);
    uint64_t word = 0;
    assert(Store::read_cached_word(second + 128, word) && word == 0x6565656565656565ULL);
    assert(Store::write_cached_word(second + 128, 0x123456789abcdef0ULL));
    assert(*reinterpret_cast<volatile uint64_t*>(second + 128) == 0x123456789abcdef0ULL);
    check_membership<Store>();
    assert(!Store::compressed_hints.possible(first) && !Store::compressed_hints.possible(second));
}

static std::atomic<unsigned> racing_faults{0};
static struct sigaction racing_handler;
static void observe_racing_fault(int signal, siginfo_t* info, void* context) {
    racing_faults.fetch_add(1, std::memory_order_relaxed);
    racing_handler.sa_sigaction(signal, info, context);
}
template <bool Reject> struct RacingCodec {
    inline static std::atomic<bool> entered{false}, resume{false};
    static int compress(const char* input, char* output, int size, int capacity, bool cold,
                        unsigned char& codec) {
        entered.store(true, std::memory_order_release);
        while (!resume.load(std::memory_order_acquire))
            std::this_thread::yield();
        if constexpr (Reject) {
            assert(capacity >= size + 1);
            output[0] = 0;
            std::memcpy(output + 1, input, size);
            codec = 0;
            return size + 1;
        }
        return RunCodec::compress(input, output, size, capacity, cold, codec);
    }
    static int decode(const char* input, char* output, int size, int capacity, unsigned char codec) {
        return RunCodec::decode(input, output, size, capacity, codec);
    }
};
template <bool Reject> static void negative_read_race() {
    using Codec = RacingCodec<Reject>;
    using Cache = CompressedPages::Store<Codec, DecodeCounter, 4>;
    Cache::deferred_protection = Store::deferred_protection;
    auto memory = allocate(1);
    std::memset(memory, 0x57, 4096);
    uintptr_t address = uintptr_t(memory);
    assert(Cache::install(&address, 1, eligible));
    assert(!sigaction(SIGSEGV, nullptr, &racing_handler));
    auto wrapper = racing_handler;
    wrapper.sa_sigaction = observe_racing_fault;
    assert(!sigaction(SIGSEGV, &wrapper, nullptr));
    std::atomic<bool> negative{false};
    bool compressed = false;
    std::thread writer([&] { compressed = Cache::compress(0); });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!Codec::entered.load(std::memory_order_acquire)) {
        assert(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
    }
    std::thread reader([&] {
        uint64_t value = 0xabcdef;
        assert(!Cache::read_cached_word(address + 128, value) && value == 0xabcdef);
        negative.store(true, std::memory_order_release);
        assert(*reinterpret_cast<volatile uint64_t*>(memory + 128) == 0x5757575757575757ULL);
    });
    while (!negative.load(std::memory_order_acquire) || !racing_faults.load(std::memory_order_acquire)) {
        assert(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
    }
    Codec::resume.store(true, std::memory_order_release);
    writer.join();
    reader.join();
    assert(compressed == !Reject && racing_faults.load() == 1);
    check_membership<Cache>();
    assert(!Cache::compressed_hints.possible(address));
}

static volatile sig_atomic_t initial_faults;
static uintptr_t initial_protected_begin, initial_protected_end;
static void initial_protection_fault(int, siginfo_t* info, void*) {
    const auto address = reinterpret_cast<uintptr_t>(info->si_addr) & ~uintptr_t(4095);
    if (address < initial_protected_begin || address >= initial_protected_end ||
        syscall(SYS_mprotect, reinterpret_cast<void*>(address), 4096, PROT_READ | PROT_WRITE))
        _exit(92);
    ++initial_faults;
}

static void initial_free_pages() {
    auto data = allocate(4);
    data[0] = 0x29;
    data[8192] = 0x34;
    assert(!madvise(data + 4096, 4096, MADV_DONTNEED));
    assert(!mprotect(data + 8192, 4096, PROT_READ));
    assert(!mprotect(data + 12288, 4096, PROT_NONE));
    initial_protected_begin = uintptr_t(data + 8192);
    initial_protected_end = uintptr_t(data + 16384);
    struct sigaction action{};
    action.sa_sigaction = initial_protection_fault;
    action.sa_flags = SA_SIGINFO;
    sigemptyset(&action.sa_mask);
    assert(!sigaction(SIGSEGV, &action, nullptr));
    uintptr_t addresses[]{uintptr_t(data), uintptr_t(data + 4096), uintptr_t(data + 8192),
                          uintptr_t(data + 12288)};
    owned = false;
    assert(Store::install(addresses, 4, eligible));
    assert(Store::pages[0].protection == (PROT_READ | PROT_WRITE));
    assert(Store::pages[1].protection == (PROT_READ | PROT_WRITE));
    assert(Store::pages[2].protection == PROT_READ && Store::pages[3].protection == PROT_NONE);
    for (size_t i = 0; i < 4; ++i)
        assert(!Store::compress(i));
    unsigned char resident = 1;
    assert(!mincore(data + 4096, 4096, &resident) && !(resident & 1));
    owned = true;
    assert(!Store::compress(1) && !Store::compress(2) && !Store::compress(3));
    assert(!mincore(data + 4096, 4096, &resident) && !(resident & 1));
    assert(Store::compress_address(addresses[0]) && *reinterpret_cast<volatile char*>(data) == 0x29);
    auto bytes = reinterpret_cast<volatile unsigned char*>(data);
    bytes[8192] = 0x6c;
    assert(initial_faults == 1 && bytes[8192] == 0x6c);
    assert(bytes[12288] == 0 && initial_faults == 2);
    for (size_t i = 1; i < 4; ++i) {
        assert(Store::memory_operation(SYS_mprotect, data + i * 4096, 4096,
                                       PROT_READ | PROT_WRITE) == 0);
        std::memset(data + i * 4096, int(0x40 + i), 4096);
        assert(Store::compress_address(addresses[i]));
        assert(bytes[i * 4096] == 0x40 + i);
    }
    assert(initial_faults == 2);
    assert(Store::memory_operation(SYS_munmap, data + 8192, 4096) == 0);
    assert(Store::memory_operation(SYS_mmap, data + 8192, 4096, PROT_READ | PROT_WRITE,
                                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == intptr_t(data + 8192));
    std::memset(data + 8192, 0x57, 4096);
    assert(Store::compress_address(addresses[2]) && bytes[8192] == 0x57);
}

static void compressed_sweep() {
    auto data = static_cast<char*>(mmap(nullptr, 4096, PROT_READ | PROT_WRITE,
                                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(data != MAP_FAILED);
    std::memset(data, 0x71, 4096);
    const uintptr_t address = reinterpret_cast<uintptr_t>(data);
    assert(Store::install(&address, 1, eligible));
    assert(Store::compress(0));
    std::atomic<bool> finished{false};
    std::thread sweep;
    bool completed;
    {
        Store::Guard lock;
        sweep = std::thread([&] {
            const bool compressed = Store::compress(0);
            assert(!compressed);
            finished.store(true, std::memory_order_release);
        });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!finished.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
            std::this_thread::yield();
        completed = finished.load(std::memory_order_acquire);
    }
    sweep.join();
    assert(completed);
    assert(*reinterpret_cast<volatile unsigned char*>(data) == 0x71);
    assert(!Store::compress(1) && !Store::compress(Store::page_limit));
    auto spare = reinterpret_cast<char*>(Store::pages) + 4096;
    const size_t index = 4096 / sizeof(Store::Page) + 1;
    assert(!mprotect(spare, 4096, PROT_NONE));
    assert(!Store::compress(index));
    assert(!mprotect(spare, 4096, PROT_READ | PROT_WRITE));
}

static void pinned_buffers() {
    auto* data = allocate(4);
    std::memset(data, 0x2a, 4 * 4096);
    uintptr_t addresses[4];
    for (size_t i = 0; i < 4; ++i)
        addresses[i] = uintptr_t(data + i * 4096);
    assert(Store::install(addresses, 4, eligible));
    for (size_t i = 0; i < 4; ++i)
        assert(Store::compress(i));
    Store::pin(uintptr_t(data + 4096 + 100), uintptr_t(data + 3 * 4096 - 100));
    assert(Store::pages[0].state == 1 && Store::pages[3].state == 1);
    assert(Store::pages[1].state == 0 && Store::pages[2].state == 0);
    assert(data[4096 + 100] == 0x2a && data[2 * 4096] == 0x2a);
    assert(!Store::compress(1, 1000000000ULL) && !Store::compress(2, 1000000000ULL));
    assert(Store::pages[1].state == 0 && Store::pages[2].state == 0);
    Store::pin(uintptr_t(data), uintptr_t(data));
    assert(Store::pages[0].state == 1);
}

static volatile sig_atomic_t forwarded_faults;
static void forwarded_fault(int, siginfo_t*, void*) { ++forwarded_faults; }
static void mapping_error_faults() {
    struct sigaction previous{};
    previous.sa_sigaction = forwarded_fault;
    previous.sa_flags = SA_SIGINFO;
    sigemptyset(&previous.sa_mask);
    assert(!sigaction(SIGSEGV, &previous, nullptr));
    auto* data = allocate(2);
    std::memset(data, 0x3c, 2 * 4096);
    uintptr_t addresses[] = {uintptr_t(data), uintptr_t(data + 4096)};
    assert(Store::install(addresses, 2, eligible));
    assert(Store::compress(0) && Store::compress(1));
    struct sigaction handler{};
    assert(!sigaction(SIGSEGV, nullptr, &handler) && (handler.sa_flags & SA_SIGINFO));
    siginfo_t info{};
    info.si_signo = SIGSEGV;
    info.si_code = SEGV_MAPERR;
    info.si_addr = data + 100;
    handler.sa_sigaction(SIGSEGV, &info, nullptr);
    assert(Store::pages[0].state == 0 && data[100] == 0x3c && !forwarded_faults);
    info.si_code = SI_TKILL;
    info.si_addr = data + 4096 + 100;
    handler.sa_sigaction(SIGSEGV, &info, nullptr);
    assert(Store::pages[1].state == 1 && forwarded_faults == 1);
    assert(data[4096 + 100] == 0x3c && Store::pages[1].state == 0);
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    const struct {
        const char *name;
        void (*test)();
    } tests[] = {
        {"already-compressed sweeps avoid the signal-mask lock", compressed_sweep},
        {"initial free pages, residency, original protections and mapping reuse", initial_free_pages},
        {"demand refault admission, all callers, pressure and mapping reuse", refault_admission},
        {"unchanged cold pages are checked once and writes permit retries", cold_retry},
        {"payload accounting and compaction", storage},
        {"discard, mapping failures, reuse and protection", mappings},
        {"growth, concurrent faults, writes and ownership", growth},
        {"growth beyond 128 MiB and configured capacity", expanded_growth},
        {"deferred protection and original write barriers", deferred_barrier},
        {"cached words, invalidation, permissions and root clearing", cached_words},
        {"read snapshots, concurrent publications, tagged writes and mapping reuse", snapshot_words},
        {"indexed words, eviction, reordered ownership and writes", indexed_words},
        {"cold liveness headers and original mark writes", cached_liveness},
        {"colliding compressed membership and tagged restoration", membership_collision},
        {"negative cached read racing successful compression", negative_read_race<false>},
        {"negative cached read racing rejected compression", negative_read_race<true>},
        {"pinned syscall buffers are restored and kept cold-exempt", pinned_buffers},
        {"mapping-error protection faults restore pages and user signals are forwarded", mapping_error_faults},
    };
    for (bool deferred : {false, true}) {
        for (auto test : tests) {
            if (!deferred && test.test == deferred_barrier)
                continue;
            pid_t child = fork();
            assert(child >= 0);
            if (!child) {
                Store::deferred_protection = deferred;
                test.test();
                check_membership<Store>();
                _exit(0);
            }
            int status;
            assert(waitpid(child, &status, 0) == child && WIFEXITED(status) &&
                   WEXITSTATUS(status) == 0);
            std::printf("PASS %s deferred=%d\n", test.name, deferred);
        }
    }
}
