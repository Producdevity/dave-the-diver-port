#include <SDL.h>
#include <algorithm>
#include <cassert>
#include <cstdio>
#include "../src/runtime/android/graphics.h"
#include "../src/runtime/platform/controller_events.h"
#include "../src/runtime/platform/surface_lease.h"

static void surfaceLifecycle() {
    SurfaceLease surface;
    assert(!surface.valid() && !surface.destroy() && !surface.canBind());
    assert(!surface.changeBinding(false, true) && !surface.changeBinding(true, false));
    for (int i = 0; i < 3; ++i) {
        assert(surface.acquire() && !surface.acquire());
        assert(surface.changeBinding(false, true));
        assert(surface.destroy() && surface.valid() && !surface.canBind());
        assert(!surface.acquire() && !surface.changeBinding(false, true));
        assert(surface.changeBinding(true, false));
        assert(!surface.valid() && !surface.destroy());
    }
    assert(surface.acquire());
    assert(surface.changeBinding(false, true) && surface.changeBinding(false, true));
    assert(surface.destroy());
    assert(surface.changeBinding(true, false) && surface.valid());
    assert(surface.changeBinding(true, false) && !surface.valid());
}

static void controllerLifecycle() {
    ControllerEvents queue;
    queue.add(7); queue.add(8);
    queue.button(7, SDL_CONTROLLER_BUTTON_A, true, 100);
    queue.button(7, SDL_CONTROLLER_BUTTON_A, true, 110);
    queue.button(8, SDL_CONTROLLER_BUTTON_A, true, 120);
    queue.button(7, SDL_CONTROLLER_BUTTON_A, false, 130);
    auto events = queue.take();
    assert(events.size() == 3 && events[0].device == 7 && events[1].device == 8);
    assert(events[0].code == 96 && events[0].action == 0 && events[2].action == 1);
    assert(events[2].down == 100 && events[2].time == 130);
    queue.axis(7, SDL_CONTROLLER_AXIS_LEFTX, -32768, 140);
    queue.axis(7, SDL_CONTROLLER_AXIS_RIGHTY, 32767, 150);
    queue.axis(7, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 16384, 160);
    queue.button(7, SDL_CONTROLLER_BUTTON_DPAD_LEFT, true, 170);
    queue.button(7, SDL_CONTROLLER_BUTTON_DPAD_RIGHT, true, 180);
    events = queue.take();
    assert(events.size() == 7 && events[0].motion && events[0].axes[0] == -1);
    assert(events[1].axes[14] == 1 && events[2].axes[17] == events[2].axes[23]);
    assert(events[2].axes[17] > .49f && events[2].axes[17] < .51f);
    assert(events[4].axes[15] == -1 && events[6].axes[15] == 0);
    queue.remove(7, 200);
    events = queue.take();
    assert(events.size() == 5 && events.back().motion);
    assert(std::all_of(events.back().axes.begin(), events.back().axes.end(), [](float v) { return v == 0; }));
    queue.button(7, SDL_CONTROLLER_BUTTON_A, true, 210);
    assert(queue.take().empty());
    queue.releaseAll(220);
    events = queue.take();
    assert(events.size() == 1 && events[0].device == 8 && events[0].action == 1);
    queue.releaseAll(230);
    assert(queue.take().empty());
}

int main() {
    surfaceLifecycle();
    controllerLifecycle();
    std::puts("Surface and controller lifecycle PASS");
}
