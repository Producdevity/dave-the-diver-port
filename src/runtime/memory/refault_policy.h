#pragma once
#include <cstddef>
#include <cstdint>

namespace CompressedPages {
class RefaultPolicy {
    struct Entry {
        uintptr_t address{};
        uint64_t fault_ns{};
        unsigned strikes{};
    };
    static constexpr size_t ways = 4, buckets = 256;
    Entry entries[buckets][ways]{};
    bool enabled{}, pressure{};
    size_t populated{};
    uint64_t rapid{}, deferred{}, evictions{}, bypasses{};
    static constexpr uint64_t second = 1000000000ULL;
    static uint64_t delay(unsigned strikes) {
        return (strikes >= 5 ? 60 : uint64_t(5) << (strikes - 1)) * second;
    }
    static size_t bucket(uintptr_t address) {
        const auto page = address >> 12;
        return (page ^ (page >> 8)) & (buckets - 1);
    }
    Entry* find(uintptr_t address) {
        if (!address)
            return nullptr;
        for (auto& entry : entries[bucket(address)])
            if (entry.address == address)
                return &entry;
        return nullptr;
    }
public:
    static constexpr size_t page_limit = buckets * ways;
    struct Stats {
        size_t tracked;
        uint64_t rapid_faults, deferred_attempts, evicted_history, pressure_bypasses;
    };
    void configure(bool on) {
        *this = RefaultPolicy{};
        enabled = on;
    }
    void set_pressure(bool value) { pressure = value; }
    size_t storage_bytes() const { return enabled ? (sizeof(*this) + 4095) & ~size_t(4095) : 0; }
    Stats stats() const { return {populated, rapid, deferred, evictions, bypasses}; }
    void forget(uintptr_t address) {
        if (auto entry = find(address)) {
            *entry = {};
            --populated;
        }
    }
    void demand_fault(uintptr_t address, uint64_t compressed_ns, uint64_t now) {
        if (!enabled || !address)
            return;
        if (!compressed_ns || now < compressed_ns || now - compressed_ns > second) {
            forget(address);
            return;
        }
        auto entry = find(address);
        if (!entry) {
            auto& row = entries[bucket(address)];
            entry = row;
            for (auto& candidate : row) {
                if (!candidate.address) {
                    entry = &candidate;
                    break;
                }
                if (candidate.fault_ns < entry->fault_ns)
                    entry = &candidate;
            }
            if (entry->address)
                ++evictions;
            else
                ++populated;
            *entry = {address, now, 0};
        }
        if (now < entry->fault_ns || now - entry->fault_ns > 120 * second)
            entry->strikes = 0;
        if (entry->strikes < 5)
            ++entry->strikes;
        entry->fault_ns = now;
        ++rapid;
    }
    bool allow(uintptr_t address, uint64_t now) {
        if (!enabled)
            return true;
        auto entry = find(address);
        if (!entry || now < entry->fault_ns || now - entry->fault_ns >= delay(entry->strikes))
            return true;
        if (pressure) {
            ++bypasses;
            return true;
        }
        ++deferred;
        return false;
    }
};
} // namespace CompressedPages
