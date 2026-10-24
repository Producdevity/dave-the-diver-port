#ifdef NDEBUG
#error assertions_required
#endif
#include "../src/runtime/memory/refault_policy.h"
#include <cassert>
#include <cstdio>

using Policy = CompressedPages::RefaultPolicy;
static constexpr uint64_t second = 1000000000ULL;
int main() {
    Policy policy;
    constexpr uintptr_t address = 4096;
    policy.demand_fault(address, second, second + 1);
    assert(policy.allow(address, second + 1) && !policy.stats().tracked);
    policy.configure(true);
    assert(policy.storage_bytes() <= 32768);
    assert(policy.allow(0, second));
    policy.forget(0);
    policy.demand_fault(0, second, second + 1);
    assert(!policy.stats().tracked);

    uint64_t now = 2 * second;
    const uint64_t delays[]{5, 10, 20, 40, 60, 60};
    for (uint64_t delay : delays) {
        policy.demand_fault(address, now - 1, now);
        assert(!policy.allow(address, now));
        assert(!policy.allow(address, now + delay * second - 1));
        assert(policy.allow(address, now + delay * second));
        now += delay * second;
    }
    assert(policy.stats().rapid_faults == 6 && policy.stats().tracked == 1);
    policy.set_pressure(true);
    assert(policy.allow(address, now - 1) && policy.stats().pressure_bypasses == 1);
    policy.set_pressure(false);
    assert(!policy.allow(address, now - 1));
    policy.demand_fault(address, now, now + second + 1);
    assert(!policy.stats().tracked && policy.allow(address, now + second + 1));

    policy.demand_fault(address, now + 3 * second, now + 2 * second);
    assert(!policy.stats().tracked);
    policy.demand_fault(address, now, now + 1);
    policy.forget(address);
    assert(!policy.stats().tracked && policy.allow(address, now + 1));
    policy.demand_fault(address, now, now + 1);
    now += 121 * second;
    policy.demand_fault(address, now - 1, now);
    assert(!policy.allow(address, now + 5 * second - 1));
    assert(policy.allow(address, now + 5 * second));

    policy.configure(true);
    for (size_t i = 0; i < Policy::page_limit; i++)
        policy.demand_fault((2048 + i) * 4096, (i + 1) * second, (i + 1) * second + 1);
    assert(policy.stats().tracked == Policy::page_limit && !policy.stats().evicted_history);
    policy.demand_fault((2048 + Policy::page_limit) * 4096, now, now + 1);
    assert(policy.stats().tracked == Policy::page_limit && policy.stats().evicted_history == 1);
    unsigned evicted = 0;
    for (size_t i = 0; i < Policy::page_limit; i++)
        evicted += policy.allow((2048 + i) * 4096, (i + 1) * second + 2);
    assert(evicted == 1);
    policy.configure(false);
    assert(!policy.stats().tracked && !policy.storage_bytes());
    puts("refault admission: bounded history, cooldown, pressure, expiry and reset passed");
}
