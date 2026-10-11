#include "../src/runtime/navigation/native_buffers.h"
#include "../src/runtime/navigation/updates.h"
#include <cassert>
#include <map>

namespace {
std::map<uintptr_t, void *> handles;
uintptr_t next_handle;
int graph_a, graph_b, promise_a, promise_b, updates_a, updates_b, list, single;
unsigned disposed;
uintptr_t retain(void *object, bool) {
    auto handle = ++next_handle;
    handles.emplace(handle, object);
    return handle;
}
void *target(uintptr_t handle) { return handles.at(handle); }
void release(uintptr_t handle) { assert(handles.erase(handle) == 1); }
void dispose(void *object, void *info) {
    assert(object == &graph_a && !info);
    for (const auto &entry : handles)
        assert(entry.second != &graph_a && entry.second != &promise_a &&
               entry.second != &updates_a);
    ++disposed;
}
void *lookup(const char *name) {
    if (!std::strcmp(name, "il2cpp_gchandle_new"))
        return reinterpret_cast<void *>(retain);
    if (!std::strcmp(name, "il2cpp_gchandle_get_target"))
        return reinterpret_cast<void *>(target);
    if (!std::strcmp(name, "il2cpp_gchandle_free"))
        return reinterpret_cast<void *>(release);
    assert(false);
    return nullptr;
}
void add(void *graph, void *promise, void *updates) {
    NavigationScalarUpdate::states.push_back(
        {retain(promise, false), retain(graph, false), retain(updates, false)});
    NavigationNativeData::pending.push_back({retain(promise, false), retain(graph, false)});
    NavigationNativeData::Stored stored{};
    stored.graph = retain(graph, false);
    stored.bytes[0].assign(32, 7);
    NavigationNativeData::stored.push_back(std::move(stored));
}
} // namespace

int main() {
    Managed::lookup = lookup;
    NavigationNativeData::original_dispose = dispose;
    add(&graph_a, &promise_a, &updates_a);
    add(&graph_b, &promise_b, &updates_b);
    assert(handles.size() == 12);
    NavigationNativeData::dispose(&graph_a, nullptr);
    assert(disposed == 1 && handles.size() == 6);
    assert(NavigationScalarUpdate::states.size() == 1 &&
           NavigationNativeData::pending.size() == 1 && NavigationNativeData::stored.size() == 1);
    assert(target(NavigationScalarUpdate::states[0].graph) == &graph_b);
    NavigationUpdateWindow::states.push_back({retain(&list, false), retain(&single, false), 0, 2});
    NavigationUpdateWindow::busy = true;
    NavigationUpdateWindow::shutdown();
    assert(!NavigationUpdateWindow::busy && NavigationUpdateWindow::states.empty());
    NavigationNativeData::shutdown();
    assert(handles.empty() && NavigationScalarUpdate::states.empty() &&
           NavigationNativeData::stored.empty() && NavigationNativeData::pending.empty());
    NavigationUpdateWindow::shutdown();
    NavigationNativeData::shutdown();
    std::puts("PASS cancelled graph updates, unrelated handles and repeated shutdown");
}
