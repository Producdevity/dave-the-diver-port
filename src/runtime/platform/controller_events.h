#pragma once
#include "../android/graphics.h"
#include <SDL.h>
#include <array>
#include <map>
#include <algorithm>

class ControllerEvents {
    struct State {
        std::array<bool, SDL_CONTROLLER_BUTTON_MAX> held{};
        std::array<int64_t, SDL_CONTROLLER_BUTTON_MAX> down{};
        std::array<float, 32> axes{};
    };
    std::map<int, State> devices;
    std::vector<DaveInputEvent> pending;
    static int key(int button) {
        switch (button) {
            case SDL_CONTROLLER_BUTTON_A: return 96;
            case SDL_CONTROLLER_BUTTON_B: return 97;
            case SDL_CONTROLLER_BUTTON_X: return 99;
            case SDL_CONTROLLER_BUTTON_Y: return 100;
            case SDL_CONTROLLER_BUTTON_BACK: return 109;
            case SDL_CONTROLLER_BUTTON_GUIDE: return 110;
            case SDL_CONTROLLER_BUTTON_START: return 108;
            case SDL_CONTROLLER_BUTTON_LEFTSTICK: return 106;
            case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return 107;
            case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return 102;
            case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return 103;
            case SDL_CONTROLLER_BUTTON_DPAD_UP: return 19;
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return 20;
            case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return 21;
            case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return 22;
            default: return 0;
        }
    }
    void motion(int id, const State& state, int64_t now) {
        DaveInputEvent event{};
        event.motion = true; event.device = id; event.source = 0x1000010;
        event.action = 2; event.time = now; event.axes = state.axes;
        pending.push_back(event);
    }
public:
    void add(int id) { devices.try_emplace(id); }
    void button(int id, int button, bool down, int64_t now) {
        auto found = devices.find(id);
        if (found == devices.end() || !key(button)) return;
        auto& state = found->second;
        if (state.held[button] == down) return;
        state.held[button] = down;
        if (down) state.down[button] = now;
        DaveInputEvent event{};
        event.device = id; event.source = 0x401; event.action = down ? 0 : 1;
        event.code = key(button); event.down = state.down[button]; event.time = now;
        pending.push_back(event);
        if (button >= SDL_CONTROLLER_BUTTON_DPAD_UP && button <= SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {
            state.axes[15] = int(state.held[SDL_CONTROLLER_BUTTON_DPAD_RIGHT]) - int(state.held[SDL_CONTROLLER_BUTTON_DPAD_LEFT]);
            state.axes[16] = int(state.held[SDL_CONTROLLER_BUTTON_DPAD_DOWN]) - int(state.held[SDL_CONTROLLER_BUTTON_DPAD_UP]);
            motion(id, state, now);
        }
    }
    void axis(int id, int axis, int16_t value, int64_t now) {
        static constexpr int android_axis[] = {0, 1, 11, 14, 17, 18};
        auto found = devices.find(id);
        if (found == devices.end() || axis < 0 || axis >= 6) return;
        auto& state = found->second;
        const float normalized = axis >= 4 ? std::max(0, int(value)) / 32767.f : value / (value < 0 ? 32768.f : 32767.f);
        if (state.axes[android_axis[axis]] == normalized) return;
        state.axes[android_axis[axis]] = normalized;
        if (axis >= 4) state.axes[axis == 4 ? 23 : 22] = normalized;
        motion(id, state, now);
    }
    void release(int id, int64_t now) {
        auto found = devices.find(id);
        if (found == devices.end()) return;
        for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; ++b) button(id, b, false, now);
        auto& state = found->second;
        if (std::any_of(state.axes.begin(), state.axes.end(), [](float v) { return v != 0; })) {
            state.axes.fill(0); motion(id, state, now);
        }
    }
    void remove(int id, int64_t now) { release(id, now); devices.erase(id); }
    void releaseAll(int64_t now) { for (const auto& item : devices) release(item.first, now); }
    std::vector<DaveInputEvent> take() { std::vector<DaveInputEvent> events; events.swap(pending); return events; }
};
