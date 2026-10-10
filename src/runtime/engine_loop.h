#pragma once
#include <atomic>
#include <chrono>
#include <thread>

namespace Engine {
template<class Backend> void run(Backend& backend) {
    std::atomic<bool> finished{false}, stop{false}, initialized{false};
    backend.prepare_surface();
    std::thread renderer([&] {
        backend.start_renderer();
        struct FrameReferences {
            Backend& backend;
            explicit FrameReferences(Backend& value) : backend(value) { backend.push_frame(); }
            ~FrameReferences() { backend.pop_frame(); }
        };
        for (unsigned frame = 0; !stop; ++frame) {
            FrameReferences references(backend);
            if (!backend.render_frame()) break;
            backend.after_frame(frame);
            if (frame == 0) initialized = true;
        }
        backend.stop_renderer();
        finished = true;
    });
    while (!finished) {
        if (!backend.poll_ui(initialized)) stop = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
    renderer.join();
    backend.stop_workers();
}
}
