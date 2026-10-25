#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>

namespace CodeResidency {
enum class Source : unsigned char { il2cpp, unity, metadata };
struct Range {
    uint32_t offset;
    uint16_t pages;
    Source source;
};

class Set {
    struct Region { uintptr_t address; size_t bytes; };
    static constexpr size_t page = 4096, max_pages = 1024;
    Region regions[max_pages]{};
    size_t count{}, locked{};

public:
    size_t bytes() const { return locked; }
    bool release() {
        bool result = true;
        for (size_t i = count; i; --i) {
            auto& region = regions[i - 1];
            if (!region.bytes)
                continue;
            if (munlock(reinterpret_cast<void*>(region.address), region.bytes)) {
                result = false;
                continue;
            }
            locked -= region.bytes;
            region.bytes = 0;
        }
        if (result)
            count = 0;
        return result;
    }

    bool acquire(const Range* profile, size_t length) {
        if (!profile || !length || length > max_pages || count || sysconf(_SC_PAGESIZE) != page)
            return false;
        size_t expected = 0;
        for (size_t i = 0; i < length; ++i) {
            const auto& item = profile[i];
            if (item.source > Source::metadata || !item.pages || item.offset % page ||
                item.pages > max_pages - expected)
                return false;
            if (i) {
                const auto& previous = profile[i - 1];
                if (item.source < previous.source ||
                    (item.source == previous.source &&
                     uint64_t(item.offset) < uint64_t(previous.offset) + size_t(previous.pages) * page))
                    return false;
            }
            expected += item.pages;
        }
        auto file = std::fopen("/proc/self/smaps", "r");
        if (!file)
            return false;
        static constexpr const char* names[] = {"libil2cpp.so", "libunity.so", "global-metadata.dat"};
        Region plan[max_pages];
        size_t planned = 0, matched = 0;
        bool selected = false, valid = true;
        char line[8192], path[4096], protection[5];
        while (std::fgets(line, sizeof line, file)) {
            if (selected && !std::strncmp(line, "VmFlags:", 8)) {
                const auto flag = std::strstr(line, " lo");
                if (flag && (flag[3] == ' ' || flag[3] == '\n' || !flag[3])) {
                    valid = false;
                    break;
                }
            }
            unsigned long long first, last, offset;
            const int fields = std::sscanf(line, "%llx-%llx %4s %llx %*s %*s %4095[^\n]",
                                           &first, &last, protection, &offset, path);
            if (fields < 4)
                continue;
            selected = false;
            if (fields != 5 || protection[0] != 'r' || protection[1] != '-' || last <= first ||
                last - first > UINTPTR_MAX - offset)
                continue;
            const auto basename = std::strrchr(path, '/');
            if (!basename)
                continue;
            for (size_t i = 0; i < length; ++i) {
                const auto& item = profile[i];
                if (std::strcmp(basename + 1, names[unsigned(item.source)]) ||
                    protection[2] != (item.source == Source::metadata ? '-' : 'x'))
                    continue;
                const uintptr_t begin = item.offset > offset ? item.offset : offset;
                uintptr_t end = uint64_t(item.offset) + size_t(item.pages) * page;
                if (end > offset + last - first)
                    end = offset + last - first;
                if (end <= begin)
                    continue;
                const size_t bytes = end - begin;
                if (planned == max_pages || matched > expected * page || bytes > expected * page - matched) {
                    valid = false;
                    break;
                }
                plan[planned++] = {uintptr_t(first + begin - offset), bytes};
                matched += bytes;
                selected = true;
            }
            if (!valid)
                break;
        }
        if (std::ferror(file))
            valid = false;
        std::fclose(file);
        if (!valid || matched != expected * page)
            return false;
        for (size_t i = 0; i < planned; ++i) {
            const auto& region = plan[i];
            if (mlock(reinterpret_cast<void*>(region.address), region.bytes)) {
                release();
                return false;
            }
            regions[count++] = region;
            locked += region.bytes;
        }
        return true;
    }
};
} // namespace CodeResidency
