#include "../src/runtime/memory/code_residency.h"
#include <cassert>
#include <cstdlib>
#include <fcntl.h>
#include <linux/capability.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include <string>

static long locked_kib() {
    auto file = std::fopen("/proc/self/status", "r");
    assert(file);
    char line[256];
    long value = -1;
    while (std::fgets(line, sizeof line, file))
        if (std::sscanf(line, "VmLck: %ld kB", &value) == 1)
            break;
    std::fclose(file);
    return value;
}

int main() {
    using namespace CodeResidency;
    assert(locked_kib() == 0);
    char directory[] = "/tmp/dave-residency-XXXXXX";
    assert(mkdtemp(directory));
    const auto path = std::string(directory) + "/libunity.so";
    const auto metadata_path = std::string(directory) + "/global-metadata.dat";
    const int fd = open(path.c_str(), O_RDWR | O_CREAT | O_EXCL, 0600);
    const int metadata_fd = open(metadata_path.c_str(), O_RDWR | O_CREAT | O_EXCL, 0600);
    assert(fd >= 0 && metadata_fd >= 0);
    char data[16384];
    std::memset(data, 0x5a, sizeof data);
    assert(write(fd, data, sizeof data) == sizeof data);
    assert(write(metadata_fd, data, sizeof data) == sizeof data);
    auto code = mmap(nullptr, sizeof data, PROT_READ | PROT_EXEC, MAP_PRIVATE, fd, 0);
    auto metadata = mmap(nullptr, sizeof data, PROT_READ, MAP_SHARED, metadata_fd, 0);
    auto unrelated = mmap(nullptr, 144 * 1024, PROT_READ | PROT_WRITE,
                          MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(code != MAP_FAILED && metadata != MAP_FAILED && unrelated != MAP_FAILED);
    assert(!mlock(unrelated, 144 * 1024) && locked_kib() == 144);
    Set resident;
    const Range profile[] = {{0, 1, Source::unity}, {8192, 2, Source::unity}, {4096, 1, Source::metadata}};
    assert(!resident.acquire(nullptr, 0));
    for (auto invalid : {Range{1, 1, Source::unity}, Range{0, 0, Source::unity},
                         Range{0, 2049, Source::unity}, Range{65536, 1, Source::unity},
                         Range{0, 1, Source(255)}}) {
        assert(!resident.acquire(&invalid, 1) && !resident.bytes() && locked_kib() == 144);
    }
    const Range overlapping[] = {{0, 2, Source::unity}, {4096, 1, Source::unity}};
    const Range unordered[] = {{0, 1, Source::metadata}, {0, 1, Source::unity}};
    assert(!resident.acquire(overlapping, 2) && !resident.acquire(unordered, 2));
    for (unsigned i = 0; i < 8; ++i) {
        assert(resident.acquire(profile, 3) && resident.bytes() == 16384 && locked_kib() == 160);
        assert(!resident.acquire(profile, 3) && resident.bytes() == 16384);
        assert(!std::memcmp(code, data, sizeof data) && !std::memcmp(metadata, data, sizeof data));
        assert(resident.release() && !resident.bytes() && locked_kib() == 144);
        assert(resident.release());
    }
    assert(!mprotect(code, sizeof data, PROT_READ | PROT_WRITE));
    assert(!resident.acquire(profile, 3) && !resident.bytes() && locked_kib() == 144);
    assert(!mprotect(code, sizeof data, PROT_READ | PROT_EXEC));
    auto alias = mmap(nullptr, sizeof data, PROT_READ | PROT_EXEC, MAP_PRIVATE, fd, 0);
    assert(alias != MAP_FAILED);
    assert(!resident.acquire(profile, 3) && !resident.bytes() && locked_kib() == 144);
    assert(!munmap(alias, sizeof data));
    assert(!mlock(code, 4096));
    assert(!resident.acquire(profile, 3) && locked_kib() == 148);
    assert(!munlock(code, 4096));

    const auto child = fork();
    assert(child >= 0);
    if (!child) {
        __user_cap_header_struct header{_LINUX_CAPABILITY_VERSION_3, 0};
        __user_cap_data_struct capabilities[2]{};
        assert(!syscall(SYS_capget, &header, capabilities));
        capabilities[0].effective &= ~(1u << CAP_IPC_LOCK);
        capabilities[0].permitted &= ~(1u << CAP_IPC_LOCK);
        assert(!syscall(SYS_capset, &header, capabilities));
        rlimit limit;
        assert(!getrlimit(RLIMIT_MEMLOCK, &limit));
        limit.rlim_cur = 4096;
        assert(!setrlimit(RLIMIT_MEMLOCK, &limit));
        Set partial;
        assert(!partial.acquire(profile, 3) && !partial.bytes() && locked_kib() == 0);
        _exit(0);
    }
    int status;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    assert(pread(fd, data, sizeof data, 0) == sizeof data);
    for (char value : data)
        assert(value == 0x5a);
    assert(!munlock(unrelated, 144 * 1024) && !munmap(unrelated, 144 * 1024));
    assert(locked_kib() == 0);
    assert(!munmap(code, sizeof data) && !munmap(metadata, sizeof data));
    close(fd);
    close(metadata_fd);
    assert(!unlink(path.c_str()) && !unlink(metadata_path.c_str()) && !rmdir(directory));
    std::puts("PASS code residency: immutable mappings, 8 MiB budget, alias rejection, repeated release and partial-failure rollback");
}
