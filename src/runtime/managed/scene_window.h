#pragma once
#include "scene_residency.h"
#include <chrono>
#include <cmath>
namespace SceneWindow {
using namespace SceneObjects;
inline bool enabled;
inline bool (*before_navigation)();
inline bool (*before_load)();
inline void (*after_operation)();
inline void (*on_request)(int, bool);
inline unsigned cache_seen;
inline uintptr_t pending;
inline int pending_id;
inline unsigned pending_frame;
inline bool pending_load;
inline uintptr_t loader_weak, player_weak;
struct PollCadence {
    std::chrono::steady_clock::time_point next{};
    bool due(unsigned frame, std::chrono::steady_clock::time_point now) {
        if (frame % 15 && now < next)
            return false;
        next = now + std::chrono::milliseconds(500);
        return true;
    }
};
inline PollCadence poll_cadence;
static void clear_reference(uintptr_t& weak) {
    if (weak)
        SceneObjects::release(weak);
    weak = 0;
}
static void* active_reference(uintptr_t& weak, const char* name) {
    initialize();
    if (weak) {
        auto object = SceneObjects::target(weak);
        if (object) {
            void* args[] = {object};
            auto live = call(method(object_type, "op_Implicit", 1), nullptr, args);
            if (*static_cast<bool*>(unbox(live))) {
                auto active = call(method(gameobject_type, "get_activeInHierarchy", 0), gameobject(object));
                if (*static_cast<bool*>(unbox(active)))
                    return object;
            }
        }
        clear_reference(weak);
    }
    const auto started = std::chrono::steady_clock::now();
    auto k = type("Assembly-CSharp", "", name);
    bool inactive = false;
    void* args[] = {boxedType(k), &inactive};
    auto object = call(signature(object_type, "FindObjectOfType", {"Type", "Boolean"}), nullptr, args);
    if (object)
        weak = api<uintptr_t (*)(void*, bool)>("il2cpp_gchandle_new_weakref")(object, false);
    std::fprintf(stderr, "Scene window lookup type=%s found=%d milliseconds=%.3f\n", name, object != nullptr,
                 std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
    return object;
}
static void wait_reason(const char* reason, unsigned frame) {
    if (frame % 120 == 0)
        std::fprintf(stderr, "Scene window waiting reason=%s frame=%u\n", reason, frame);
}
static void* scene_loader() {
    return active_reference(loader_weak, "SceneLoader");
}
static bool loaded(void* layer) {
    auto k = type("UnityEngine.CoreModule", "UnityEngine.SceneManagement", "SceneManager");
    void* args[] = {read(layer, "SceneName")};
    auto scene = call(method(k, "GetSceneByName", 1), nullptr, args);
    return *static_cast<bool*>(unbox(call(method(klass(scene), "get_isLoaded", 0), unbox(scene))));
}
static int id(void* layer) {
    int value = 0;
    api<void (*)(void*, void*, void*)>("il2cpp_field_get_value")(layer, field(layer, "SceneID"), &value);
    return value;
}
static float scalar(void* layer, const char* name) {
    float value = 0;
    api<void (*)(void*, void*, void*)>("il2cpp_field_get_value")(layer, field(layer, name), &value);
    return value;
}
static void start(void* layer, bool load, unsigned frame) {
    auto loader = scene_loader();
    if (!loader)
        fail("scene window loader");
    auto identity = id(layer);
    if (load && before_load && !before_load())
        return;
    void* args[] = {&identity, nullptr};
    auto routine =
        call(method(klass(loader), load ? "coLoadAdditiveScene" : "UnloadSceneAsync", load ? 2 : 1), loader, args);
    pending = SceneObjects::retain(routine);
    pending_id = identity;
    pending_load = load;
    pending_frame = frame;
    auto mono = type("UnityEngine.CoreModule", "UnityEngine", "MonoBehaviour");
    void* start_args[] = {routine};
    call(signature(mono, "StartCoroutine", {"IEnumerator"}), loader, start_args);
    std::fprintf(stderr, "Scene window request id=%d name=%s load=%d frame=%u\n", identity,
                 SceneResidency::text(read(layer, "SceneName")).c_str(), load, frame);
    if (on_request)
        on_request(identity, load);
}
static void poll(unsigned frame) {
    if (!enabled || !poll_cadence.due(frame, std::chrono::steady_clock::now()))
        return;
    if (!SceneResidency::initial_cache) {
        wait_reason("cache", frame);
        return;
    }
    if (cache_seen != SceneResidency::cache_generation) {
        if (pending) {
            SceneObjects::release(pending);
            pending = 0;
        }
        cache_seen = SceneResidency::cache_generation;
        clear_reference(loader_weak);
        clear_reference(player_weak);
    }
    initialize();
    auto loader = scene_loader();
    if (!loader) {
        wait_reason("loader", frame);
        return;
    }
    auto changing = call(method(klass(loader), "get_IsChangingScene", 0), loader);
    if (*static_cast<bool*>(unbox(changing))) {
        wait_reason("transition", frame);
        return;
    }
    auto source = SceneObjects::target(SceneResidency::initial_cache);
    auto count = *static_cast<int*>(unbox(call(method(klass(source), "get_Count", 0), source)));
    if (pending) {
        for (int i = 0; i < count; ++i) {
            void* args[] = {&i};
            auto layer = call(method(klass(source), "get_Item", 1), source, args);
            if (id(layer) != pending_id)
                continue;
            int state = 0;
            auto routine = SceneObjects::target(pending);
            api<void (*)(void*, void*, void*)>("il2cpp_field_get_value")(routine, field(routine, "<>1__state"), &state);
            if (frame > pending_frame + 30 && state == -1 && loaded(layer) == pending_load) {
                if (before_navigation && !before_navigation())
                    return;
                SceneObjects::release(pending);
                pending = 0;
                std::fprintf(stderr, "Scene window complete id=%d load=%d frame=%u\n", pending_id, pending_load, frame);
                if (after_operation)
                    after_operation();
                return;
            }
        }
        if (frame > pending_frame + 1800)
            fail("scene window operation timeout");
        return;
    }
    bool resident = false;
    for (int i = 0; i < count; ++i) {
        void* item[] = {&i};
        if (loaded(call(method(klass(source), "get_Item", 1), source, item))) {
            resident = true;
            break;
        }
    }
    if (!resident) {
        clear_reference(player_weak);
        return;
    }
    auto player = active_reference(player_weak, "PlayerCharacter");
    if (!player) {
        wait_reason("player", frame);
        return;
    }
    auto breath = call(method(klass(player), "get_BreathHandler", 0), player);
    if (!breath)
        return;
    auto depth = read(breath, "m_CharacterDepth");
    if (!depth)
        return;
    auto value = call(method(klass(depth), "GetcurrentPlayerDepth", 0), depth);
    float y = -*static_cast<float*>(unbox(value));
    if (!std::isfinite(y))
        fail("scene window player position");
    int resident_count = 0;
    bool inside_region = false;
    for (int i = 0; i < count; ++i) {
        void* args[] = {&i};
        auto layer = call(method(klass(source), "get_Item", 1), source, args);
        inside_region |= y <= scalar(layer, "TopYCoord") + 5.f && y >= scalar(layer, "BottomYCoord") - 5.f;
        if (loaded(layer))
            ++resident_count;
    }
    if (frame % 120 == 0)
        std::fprintf(stderr, "Scene window position y=%g regions=%d resident=%d inside=%d\n", y, count, resident_count,
                     inside_region);
    if (!inside_region)
        return;
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < count; ++i) {
            void* item[] = {&i};
            auto layer = call(method(klass(source), "get_Item", 1), source, item);
            bool required = false;
            api<void (*)(void*, void*, void*)>("il2cpp_field_get_value")(layer, field(layer, "PreloadAndNotUnloadable"),
                                                                         &required);
            auto high = scalar(layer, "TopYCoord"), low = scalar(layer, "BottomYCoord");
            if (high < low)
                fail("scene window bounds");
            float distance = y > high ? y - high : (y < low ? low - y : 0.f);
            bool resident = loaded(layer);
            if (pass == 0 && !resident && (required || distance < 24.f)) {
                start(layer, true, frame);
                return;
            }
            if (pass == 1 && resident && resident_count > 1 && !required && distance > 32.f) {
                start(layer, false, frame);
                return;
            }
        }
}
static void enable() {
    enabled = true;
    std::fprintf(stderr, "Scene window enabled prefetch=24 release=32\n");
}
} // namespace SceneWindow
