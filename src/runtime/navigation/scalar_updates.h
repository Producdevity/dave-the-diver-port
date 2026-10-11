#pragma once
#include "types.h"
namespace NavigationScalarUpdate {
using namespace SceneObjects;
using Point = NavigationTypes::Point;
using Rect = NavigationTypes::Rect;
struct State {
    uintptr_t promise, graph, updates;
};
static std::vector<State> states;
static uintptr_t base;
static void cancel(void *graph = nullptr) {
    for (auto it = states.begin(); it != states.end();) {
        if (graph && SceneObjects::target(it->graph) != graph) {
            ++it;
            continue;
        }
        SceneObjects::release(it->promise);
        SceneObjects::release(it->graph);
        SceneObjects::release(it->updates);
        it = states.erase(it);
    }
}
static int value(void *o, const char *name) { return NavigationTypes::scalar(o, name); }
static int count(void *list) {
    return *static_cast<int *>(
        SceneObjects::unbox(call(method(klass(list), "get_Count", 0), list)));
}
static void *item(void *list, int i) {
    void *args[] = {&i};
    return call(method(klass(list), "get_Item", 1), list, args);
}
static bool eligible(void *graph, void *updates) {
    if (std::strcmp(api<const char *(*)(void *)>("il2cpp_class_get_name")(klass(graph)),
                    "GridGraph") ||
        value(graph, "erodeIterations") || !value(graph, "cutCorners") ||
        value(graph, "neighbours") != 1)
        return false;
    auto collision = read(graph, "collision");
    if (!value(collision, "use2D"))
        return false;
    auto rules = read(graph, "rules");
    if (!rules || count(read(rules, "rules")))
        return false;
    auto n = count(updates);
    if (n < 1 || n > 128)
        return false;
    for (int i = 0; i < n; i++) {
        auto u = item(updates, i);
        if (std::strcmp(api<const char *(*)(void *)>("il2cpp_class_get_name")(klass(u)),
                        "GraphUpdateObject") ||
            !value(u, "updatePhysics") || !value(u, "resetPenaltyOnPhysics") ||
            value(u, "modifyWalkability") || value(u, "modifyTag") || value(u, "addPenalty") ||
            read(u, "shape"))
            return false;
    }
    if (!base)
        base = reinterpret_cast<uintptr_t>(lookup("il2cpp_init")) - 0x5bd45b4;
    return true;
}
static void schedule(void *promise, void *graph, void *updates) {
    if (!promise)
        fail("scalar update promise");
    auto children = *reinterpret_cast<void **>(static_cast<char *>(promise) + 16);
    if (count(children) != count(updates))
        fail("scalar update count");
    for (int i = 0; i < count(children); i++) {
        auto child = item(children, i);
        if (std::strcmp(api<const char *(*)(void *)>("il2cpp_class_get_name")(klass(child)),
                        "GridGraphUpdatePromise"))
            fail("scalar update child");
        *reinterpret_cast<unsigned char *>(static_cast<char *>(child) + 0x88) = 1;
    }
    states.push_back({SceneObjects::retain(promise), SceneObjects::retain(graph),
                      SceneObjects::retain(updates)});
}
static void dirty(void *graph, void *context, Rect rect) {
    if (rect.xmin > rect.xmax || rect.ymin > rect.ymax)
        return;
    struct Bounds {
        float v[6];
    };
    auto bounds =
        reinterpret_cast<Bounds (*)(void *, Rect, void *)>(base + 0x74c4018)(graph, rect, nullptr);
    void *cursor = nullptr, *selected = nullptr;
    while (auto m = api<void *(*)(void *, void **)>("il2cpp_class_get_methods")(klass(context),
                                                                                &cursor)) {
        const char *name = api<const char *(*)(void *)>("il2cpp_method_get_name")(m);
        auto len = std::strlen(name);
        if (len >= 11 && !std::strcmp(name + len - 11, "DirtyBounds") &&
            api<unsigned (*)(void *)>("il2cpp_method_get_param_count")(m) == 1) {
            if (selected)
                fail("scalar dirty bounds ambiguous");
            selected = m;
        }
    }
    if (!selected)
        fail("scalar dirty bounds method");
    void *args[] = {&bounds};
    call(selected, context, args);
}
static bool apply(void *promise, void *context) {
    auto it = std::find_if(states.begin(), states.end(), [promise](const State &s) {
        return SceneObjects::target(s.promise) == promise;
    });
    if (it == states.end())
        return false;
    auto graph = SceneObjects::target(it->graph), updates = SceneObjects::target(it->updates),
         array = read(graph, "nodes"), collision = read(graph, "collision");
    const int w = value(graph, "width"), h = value(graph, "depth");
    if (length(array) != size_t(w) * h)
        fail("scalar graph dimensions");
    auto nodes = reinterpret_cast<unsigned char **>(static_cast<char *>(array) + 32);
    unsigned checks = 0;
    for (int i = 0; i < count(updates); i++) {
        auto u = item(updates, i);
        float bounds[6];
        api<void (*)(void *, void *, void *)>("il2cpp_field_get_value")(u, field(u, "bounds"),
                                                                        bounds);
        auto rect = reinterpret_cast<Rect (*)(void *, void *, void *)>(base + 0x74c5534)(
            graph, bounds, nullptr);
        Rect original, physics, erosion, affected;
        reinterpret_cast<void (*)(void *, Rect, Rect *, Rect *, Rect *, Rect *, void *)>(
            base + 0x74cb234)(graph, rect, &original, &physics, &erosion, &affected, nullptr);
        for (int y = physics.ymin; y <= physics.ymax; y++)
            for (int x = physics.xmin; x <= physics.xmax; x++) {
                if (x < 0 || x >= w || y < 0 || y >= h)
                    fail("scalar physics rectangle");
                auto node = nodes[y * w + x];
                auto p = reinterpret_cast<int *>(node + 28);
                Point point{p[0] * .001f, p[1] * .001f, p[2] * .001f};
                bool walk = reinterpret_cast<bool (*)(void *, Point, void *)>(base + 0x7465420)(
                    collision, point, nullptr);
                reinterpret_cast<void (*)(void *, bool, void *)>(base + 0x74af36c)(node, walk,
                                                                                   nullptr);
                reinterpret_cast<void (*)(void *, bool, void *)>(base + 0x74ddbfc)(node, walk,
                                                                                   nullptr);
                reinterpret_cast<void (*)(void *, unsigned, void *)>(base + 0x74af2b4)(
                    node, value(graph, "initialPenalty"), nullptr);
                ++checks;
            }
        const int dx[] = {0, 1, 0, -1, 1, 1, -1, -1}, dy[] = {-1, 0, 1, 0, -1, 1, 1, -1};
        for (int y = affected.ymin; y <= affected.ymax; y++)
            for (int x = affected.xmin; x <= affected.xmax; x++) {
                if (x < 0 || x >= w || y < 0 || y >= h)
                    fail("scalar affected rectangle");
                auto node = nodes[y * w + x];
                unsigned bits = 0;
                if (*reinterpret_cast<unsigned *>(node + 20) & 1)
                    for (int k = 0; k < 8; k++) {
                        int nx = x + dx[k], ny = y + dy[k];
                        if (nx < 0 || nx >= w || ny < 0 || ny >= h ||
                            !(*reinterpret_cast<unsigned *>(nodes[ny * w + nx] + 20) & 1))
                            continue;
                        if (k >= 4) {
                            int a = (k - 4) % 4, b = (a + 1) % 4;
                            if (!(bits & (1u << a)) && !(bits & (1u << b)))
                                continue;
                        }
                        bits |= 1u << k;
                    }
                reinterpret_cast<void (*)(void *, unsigned, void *)>(base + 0x74dc59c)(node, bits,
                                                                                       nullptr);
            }
        dirty(graph, context, affected);
    }
    std::fprintf(stderr, "Navigation scalar applied graph=%p updates=%d collision_checks=%u\n",
                 graph, count(updates), checks);
    SceneObjects::release(it->promise);
    SceneObjects::release(it->graph);
    SceneObjects::release(it->updates);
    states.erase(it);
    return true;
}
} // namespace NavigationScalarUpdate
