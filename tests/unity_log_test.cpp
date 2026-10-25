#include "../src/runtime/platform/unity_log.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <iterator>

struct Record {
    unsigned calls;
    int level, options;
    const void* message;
    uintptr_t context;
};
static Record record;
static void capture(int level, int options, const void* message, uintptr_t context) {
    record = {record.calls + 1, level, options, message, context};
}
static void check(UnityLog::Write entry) {
    const char message[] = "Native log message";
    for (int level : {-1, 0, 1, 2, 3, 4, 5})
        for (int options : {0, 1, 0x80}) {
            const auto calls = record.calls;
            const uintptr_t context = 0x123456789abcdef0ULL;
            entry(level, options, message, context);
            assert(record.calls == calls + 1);
            assert(record.level == level && record.message == message && record.context == context);
            if ((level == 2 || level == 3) && options == 0)
                assert(record.options == 1);
            else
                assert(record.options == options);
        }
    entry(3, 0, nullptr, 0);
    assert(record.level == 3 && record.options == 1 && !record.message && !record.context);
}
int main() {
    UnityLog::original = capture;
    check(UnityLog::write);
#if defined(__aarch64__) && defined(__linux__)
    auto page = static_cast<uint32_t*>(mmap(nullptr, 4096, PROT_READ | PROT_WRITE,
                                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(page != MAP_FAILED);
    const uint32_t code[] = {
        0xd101c3ff, 0xf90023fe, 0xa90557f6, 0xa9064ff4,
        0xa9464ff4, 0xf94023fe, 0xa94557f6, 0x9101c3ff,
        0x58000050, 0xd61f0200,
    };
    std::memcpy(page, code, sizeof code);
    const uintptr_t target = reinterpret_cast<uintptr_t>(capture);
    std::memcpy(page + std::size(code), &target, sizeof target);
    __builtin___clear_cache(reinterpret_cast<char*>(page), reinterpret_cast<char*>(page) + 48);
    assert(!mprotect(page, 4096, PROT_READ | PROT_EXEC));
    UnityLog::install(reinterpret_cast<uintptr_t>(page) - 0x5dfa10);
    check(reinterpret_cast<UnityLog::Write>(page));
    assert(!munmap(page, 4096));
#endif
    std::puts("PASS native log arguments/options and retained error, assert and exception diagnostics");
}
