#include "../src/runtime/managed/api.h"
#include "../src/runtime/managed/arm64_hook.h"
#include <cassert>
#include <sys/wait.h>

static uintptr_t (*original)();
static uintptr_t replacement() { return original() + 25; }
static size_t page_size;

static uint32_t* code(const uint32_t* words, size_t count, bool crossing = false) {
    auto memory = static_cast<char*>(mmap(nullptr, page_size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(memory != MAP_FAILED);
    auto start = reinterpret_cast<uint32_t*>(memory + (crossing ? page_size - 8 : 0));
    std::memcpy(start, words, count * sizeof(*words));
    __builtin___clear_cache(reinterpret_cast<char*>(start), reinterpret_cast<char*>(start + count));
    assert(mprotect(memory, page_size * 2, PROT_READ | PROT_EXEC) == 0);
    return start;
}

static void destroy(uint32_t* start, bool crossing = false) {
    assert(munmap(reinterpret_cast<char*>(start) - (crossing ? page_size - 8 : 0), page_size * 2) == 0);
}

static void installs_and_forwards(bool crossing) {
    const uint32_t words[] = {0xd2800220, 0xd503201f, 0xd503201f, 0xd503201f, 0xd65f03c0};
    auto start = code(words, 5, crossing);
    auto entry = reinterpret_cast<uintptr_t (*)()>(start);
    assert(entry() == 17);
    original = reinterpret_cast<uintptr_t (*)()>(Arm64Hook::install(reinterpret_cast<uintptr_t>(start), words, reinterpret_cast<void*>(replacement)));
    assert(original && original() == 17 && entry() == 42);
    assert(munmap(reinterpret_cast<void*>(original), page_size) == 0);
    destroy(start, crossing);
}

static void relocates_page_addresses() {
    for (uint32_t instruction : {0xd0000000u, 0xf0ffffe0u}) {
        const uint32_t words[] = {instruction, 0x91060000, 0xd503201f, 0xd503201f, 0xd65f03c0};
        auto start = code(words, 5);
        auto entry = reinterpret_cast<uintptr_t (*)()>(start);
        auto expected = (reinterpret_cast<uintptr_t>(start) & ~uintptr_t(4095)) + (instruction == 0xd0000000 ? 8192 : -4096) + 384;
        assert(entry() == expected);
        original = reinterpret_cast<uintptr_t (*)()>(Arm64Hook::install(reinterpret_cast<uintptr_t>(start), words, reinterpret_cast<void*>(replacement)));
        assert(original && original() == expected && entry() == expected + 25);
        assert(munmap(reinterpret_cast<void*>(original), page_size) == 0);
        destroy(start);
    }
}

static void relocates_calls() {
    const uint32_t words[] = {0xa9bf7bfd, 0x910003fd, 0x94000006, 0xd503201f, 0xa8c17bfd, 0xd65f03c0, 0xd503201f, 0xd503201f, 0xd28000e0, 0xd65f03c0};
    auto start = code(words, 10);
    auto entry = reinterpret_cast<uintptr_t (*)()>(start);
    assert(entry() == 7);
    original = reinterpret_cast<uintptr_t (*)()>(Arm64Hook::install(reinterpret_cast<uintptr_t>(start), words, reinterpret_cast<void*>(replacement)));
    assert(original && original() == 7 && entry() == 32);
    assert(munmap(reinterpret_cast<void*>(original), page_size) == 0);
    destroy(start);
}

static uintptr_t (*branch_original)(uintptr_t);
static uintptr_t branch_replacement(uintptr_t value) { return branch_original(value) + 25; }
static void relocates_zero_branches() {
    for (uint32_t branch : {0xb4000048u, 0xb5000048u, 0x34000048u, 0x35000048u}) {
        const uint32_t words[] = {0xaa0003e8, branch, 0xd65f03c0, 0x91000800, 0xd65f03c0};
        auto start = code(words, 5, true);
        auto entry = reinterpret_cast<uintptr_t (*)(uintptr_t)>(start);
        const auto zero = entry(0), nonzero = entry(7);
        branch_original = reinterpret_cast<decltype(branch_original)>(Arm64Hook::install(
            reinterpret_cast<uintptr_t>(start), words, reinterpret_cast<void*>(branch_replacement)));
        assert(branch_original && branch_original(0) == zero && branch_original(7) == nonzero);
        assert(entry(0) == zero + 25 && entry(7) == nonzero + 25);
        assert(munmap(reinterpret_cast<void*>(branch_original), page_size) == 0);
        destroy(start, true);
    }
    const uint32_t words[] = {0xaa0003e8, 0xb4000068, 0xd65f03c0, 0xd503201f, 0x91000800, 0xd65f03c0};
    auto start = code(words, 6);
    auto entry = reinterpret_cast<uintptr_t (*)(uintptr_t)>(start);
    assert(entry(0) == 2 && entry(7) == 7);
    branch_original = reinterpret_cast<decltype(branch_original)>(Arm64Hook::install(
        reinterpret_cast<uintptr_t>(start), words, reinterpret_cast<void*>(branch_replacement)));
    assert(branch_original && branch_original(0) == 2 && branch_original(7) == 7);
    assert(entry(0) == 27 && entry(7) == 32);
    assert(munmap(reinterpret_cast<void*>(branch_original), page_size) == 0);
    destroy(start);
}

static void rejects_without_modifying() {
    for (uint32_t instruction : {0x10000000u, 0x14000004u, 0x54000080u, 0x36000080u, 0x58000080u, 0x94000002u}) {
        const uint32_t words[] = {instruction, 0xd503201f, 0xd503201f, 0xd503201f, 0xd65f03c0};
        auto start = code(words, 5);
        assert(!Arm64Hook::install(reinterpret_cast<uintptr_t>(start), words, reinterpret_cast<void*>(replacement)));
        assert(std::memcmp(start, words, sizeof(words)) == 0);
        destroy(start);
    }
    const uint32_t words[] = {0xd503201f, 0xd503201f, 0xd503201f, 0xd503201f, 0xd65f03c0};
    auto start = code(words, 5);
    const uint32_t wrong[] = {0xd2800220, 0xd503201f, 0xd503201f, 0xd503201f};
    assert(!Arm64Hook::install(reinterpret_cast<uintptr_t>(start), wrong, reinterpret_cast<void*>(replacement)));
    assert(!Arm64Hook::install(reinterpret_cast<uintptr_t>(start), words, nullptr));
    assert(std::memcmp(start, words, sizeof(words)) == 0);
    destroy(start);
}

static void missing_api_fails_closed() {
    auto child = fork();
    assert(child >= 0);
    if (!child) { Managed::lookup = nullptr; Managed::api<void (*)()>("missing"); _exit(1); }
    int status = 0;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 91);
}

int main() {
    static_assert(sizeof(void*) == 8);
    page_size = size_t(sysconf(_SC_PAGESIZE));
    installs_and_forwards(false);
    installs_and_forwards(true);
    relocates_page_addresses();
    relocates_calls();
    relocates_zero_branches();
    rejects_without_modifying();
    missing_api_fails_closed();
    std::puts("PASS ARM64 version guards, relocation, forwarding, page boundaries and managed API failure");
}
