#include "../src/runtime/engine_loop.h"
#include <cassert>
#include <cstdio>

struct Backend {
    std::thread::id ui = std::this_thread::get_id(), render;
    std::atomic<bool> started{false}, configured{false}, stopped{false};
    unsigned limit, frames{}, references{}, completed{}, polls{};
    bool close_window, prepared{}, workers_stopped{};
    Backend(unsigned count, bool close) : limit(count), close_window(close) {}
    void prepare_surface() { assert(std::this_thread::get_id() == ui); prepared = true; }
    void start_renderer() {
        assert(prepared);
        render = std::this_thread::get_id();
        assert(render != ui);
        started = true;
    }
    void push_frame() { assert(std::this_thread::get_id() == render && references == 0); ++references; }
    void pop_frame() { assert(std::this_thread::get_id() == render && references == 1); --references; }
    bool render_frame() { assert(references == 1); return frames++ < limit; }
    void after_frame(unsigned frame) {
        assert(frame == completed++ && references == 1);
        if (frame == 0) configured = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    void stop_renderer() { assert(references == 0 && std::this_thread::get_id() == render); stopped = true; }
    bool poll_ui(bool initialized) {
        assert(std::this_thread::get_id() == ui && prepared);
        if (initialized) assert(configured);
        ++polls;
        return !close_window;
    }
    void stop_workers() { assert(stopped && std::this_thread::get_id() == ui); workers_stopped = true; }
};

int main() {
    Backend normal(12, false);
    Engine::run(normal);
    assert(normal.frames == 13 && normal.completed == 12 && normal.workers_stopped);
    Backend empty(0, false);
    Engine::run(empty);
    assert(empty.frames == 1 && empty.completed == 0 && !empty.configured && empty.workers_stopped);
    for (unsigned i = 0; i < 16; ++i) {
        Backend closed(100, true);
        Engine::run(closed);
        assert(closed.completed < 100 && closed.workers_stopped && closed.references == 0);
    }
    std::puts("PASS renderer EOF, startup references, UI close and joined teardown");
}
