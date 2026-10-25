#include "../src/runtime/managed/fish_spawn_assets.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <map>

struct Allocator {
    bool alive = true, resident = false, selectable = true;
    unsigned choices{};
};

struct Backend {
    struct Spec {};
    inline static Spec spec;
    inline static bool changing, done, consume = true;
    inline static unsigned selections, starts, releases, completions, owner_releases;
    inline static uintptr_t next = 1;
    inline static std::map<uintptr_t, Allocator*> owners;
    inline static std::map<uintptr_t, bool> leases;

    static bool changing_scene() { return changing; }
    static bool valid(void* object) { return static_cast<Allocator*>(object)->alive; }
    static const Spec* select(void* object, void*) {
        ++selections;
        auto& allocator = *static_cast<Allocator*>(object);
        if (!allocator.selectable || allocator.resident)
            return nullptr;
        if (!allocator.choices)
            ++allocator.choices;
        return &spec;
    }
    static uintptr_t retain_owner(void* object) {
        auto handle = next++;
        assert(owners.emplace(handle, static_cast<Allocator*>(object)).second);
        return handle;
    }
    static void* owner_target(uintptr_t handle) { return owners.at(handle); }
    static void release_owner(uintptr_t& handle) {
        assert(owners.erase(handle) == 1);
        ++owner_releases;
        handle = 0;
    }
    static uintptr_t begin_asset(const Spec&) {
        assert(leases.empty());
        auto handle = next++;
        assert(leases.emplace(handle, false).second);
        ++starts;
        return handle;
    }
    static bool asset_ready(uintptr_t handle) {
        assert(leases.count(handle) == 1);
        return done;
    }
    static void release_asset(uintptr_t& handle) {
        assert(leases.erase(handle) == 1);
        ++releases;
        handle = 0;
    }
    static void complete(void* owner, const Spec&, uintptr_t& lease) {
        assert(done && valid(owner) && leases.count(lease) == 1);
        static_cast<Allocator*>(owner)->resident = true;
        ++completions;
        if (consume)
            release_asset(lease);
    }
    [[noreturn]] static void fail(const char*) { std::abort(); }
};

using Queue = FishSpawnAssets::Queue<Backend>;

static void empty() {
    assert(Backend::owners.empty() && Backend::leases.empty());
    assert(Backend::starts == Backend::releases);
    assert(Backend::starts == Backend::owner_releases);
}

int main() {
    Queue queue;
    Allocator first, second;
    assert(queue.active() && !queue.busy());
    assert(queue.ready(&first, nullptr) == 0);
    assert(first.choices == 1 && Backend::starts == 1);
    assert(!queue.configure(false) && queue.active());
    for (unsigned frame = 1; frame <= 60; ++frame) {
        queue.poll(frame);
        assert(queue.ready(&second, nullptr) == 0);
    }
    assert(second.choices == 0 && Backend::selections == 1);
    assert(Backend::leases.size() == 1 && Backend::owners.size() == 1);
    Backend::done = true;
    queue.poll(61);
    assert(!queue.busy() && first.resident && first.choices == 1);
    assert(queue.stats.starts == 1 && queue.stats.completed == 1 && queue.stats.yields == 61);
    assert(queue.ready(&first, nullptr) == 1);
    empty();

    Backend::done = false;
    queue.poll(62);
    assert(queue.ready(&second, nullptr) == 0);
    assert(second.choices == 1);
    Backend::changing = true;
    queue.poll(72);
    assert(!queue.busy() && !second.resident && queue.stats.cancelled == 1);
    auto selections = Backend::selections;
    assert(queue.ready(&second, nullptr) == 1 && Backend::selections == selections);
    empty();
    Backend::changing = false;

    assert(queue.ready(&second, nullptr) == 0);
    second.alive = false;
    queue.poll(78);
    assert(!queue.busy() && !second.resident && queue.stats.cancelled == 2);
    empty();
    second.alive = true;
    assert(queue.ready(&second, nullptr) == 0);
    Backend::owners.begin()->second = &first;
    queue.poll(84);
    assert(!queue.busy() && queue.stats.cancelled == 3);
    empty();
    assert(queue.ready(&second, nullptr) == 0);
    Backend::owners.begin()->second = nullptr;
    queue.poll(90);
    assert(!queue.busy() && queue.stats.cancelled == 4);
    empty();

    auto starts = Backend::starts;
    assert(queue.ready(&second, nullptr) == 0 && Backend::starts == starts + 1);
    Backend::done = true;
    assert(queue.ready(&second, nullptr) == 1);
    assert(!queue.busy() && second.resident && second.choices == 1);
    empty();

    Allocator third;
    for (unsigned i = 0; i < 10; ++i)
        assert(queue.ready(&third, nullptr) == 0);
    assert(Backend::starts == starts + 1 && third.choices == 1 && !queue.busy());
    queue.poll(91);
    assert(queue.ready(&third, nullptr) == 0 && Backend::starts == starts + 2);
    assert(queue.ready(&third, nullptr) == 1 && third.resident && !queue.busy());
    queue.poll(91);

    Allocator unused;
    Backend::consume = false;
    assert(queue.ready(&unused, nullptr) == 0 && !queue.busy());
    queue.poll(92);
    assert(queue.ready(&unused, nullptr) == 0);
    queue.poll(96);
    assert(!queue.busy() && unused.resident);
    empty();
    Backend::consume = true;

    Allocator stopping;
    Backend::done = false;
    queue.poll(97);
    assert(queue.ready(&stopping, nullptr) == 0);
    queue.cancel();
    queue.cancel();
    assert(queue.stats.cancelled == 5 && !queue.busy() && !stopping.resident);
    empty();
    assert(queue.configure(false));
    selections = Backend::selections;
    assert(queue.ready(&stopping, nullptr) == 1 && Backend::selections == selections);
    assert(queue.configure(true));
    stopping.selectable = false;
    assert(queue.ready(&stopping, nullptr) == 1 && !queue.busy());
    assert(Backend::starts == queue.stats.completed + queue.stats.cancelled);
    empty();
    std::puts("Fish asset queue PASS: paced asynchronous loads, selection, ownership and cancellation");
}
