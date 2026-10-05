#include "compressed_pages.h"
#include <cassert>
#include <cstdio>
#include <sys/wait.h>
#include <thread>
#include <vector>

struct RunCodec {
    static int compress(const char *input, char *output, int size, int capacity) {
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
    static int decode(const char *input, char *output, int size, int capacity) {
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

static char *allocate(size_t pages) {
    auto p = static_cast<char *>(
        mmap(nullptr, pages * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(p != MAP_FAILED);
    return p;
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
        ssize_t(storage_pages * 4096 + count * (sizeof(Store::Page) + 2 * sizeof(unsigned)));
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

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    const struct {
        const char *name;
        void (*test)();
    } tests[] = {
        {"payload accounting and compaction", storage},
        {"discard, mapping failures, reuse and protection", mappings},
        {"growth, concurrent faults, writes and ownership", growth},
    };
    for (auto test : tests) {
        pid_t child = fork();
        assert(child >= 0);
        if (!child) {
            test.test();
            _exit(0);
        }
        int status;
        assert(waitpid(child, &status, 0) == child && WIFEXITED(status) &&
               WEXITSTATUS(status) == 0);
        std::printf("PASS %s\n", test.name);
    }
}
