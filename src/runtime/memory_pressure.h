#pragma once

namespace MemoryPressure {
struct Thresholds {
    unsigned long enter_kib;
    unsigned long recover_kib;

    constexpr bool required(unsigned long available_kib, bool recovering) const {
        return available_kib < (recovering ? recover_kib : enter_kib);
    }
};

inline constexpr Thresholds gameplay{80UL * 1024, 96UL * 1024};
inline constexpr Thresholds loading{192UL * 1024, 224UL * 1024};
}
