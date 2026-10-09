#pragma once
#include <map>
#include "controller_events.h"
#include <chrono>

#define INPUT_SDL_FUNCTIONS(X) \
 X(SDL_NumJoysticks) X(SDL_IsGameController) X(SDL_GameControllerOpen) X(SDL_GameControllerClose) \
 X(SDL_GameControllerGetJoystick) X(SDL_GameControllerName) X(SDL_GameControllerMapping) \
 X(SDL_GameControllerGetBindForAxis) X(SDL_GameControllerGetBindForButton) X(SDL_free) \
 X(SDL_JoystickInstanceID) X(SDL_JoystickGetGUID) X(SDL_JoystickGetGUIDString) \
 X(SDL_JoystickGetVendor) X(SDL_JoystickGetProduct)
#define INPUT_DECLARE(name) static decltype(&name) input_##name;
INPUT_SDL_FUNCTIONS(INPUT_DECLARE)
#undef INPUT_DECLARE
struct OpenGamepad { SDL_GameController* handle; DaveInputDevice info; };
static std::map<int, OpenGamepad> gamepads;
static std::vector<DaveInputDevice> input_snapshot;
static std::mutex input_mutex;
static int next_controller_number = 1;
static ControllerEvents controller_events;
static int64_t inputTime() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
std::vector<DaveInputEvent> dave_input_events() { return controller_events.take(); }

static void publishInputDevices() {
    std::lock_guard<std::mutex> lock(input_mutex);
    input_snapshot.clear();
    for (const auto& item : gamepads) input_snapshot.push_back(item.second.info);
}
std::vector<DaveInputDevice> dave_input_devices() {
    std::lock_guard<std::mutex> lock(input_mutex);
    return input_snapshot;
}
static void describeGamepad(OpenGamepad& pad) {
    auto* joystick = input_SDL_GameControllerGetJoystick(pad.handle);
    auto& info = pad.info;
    info.id = input_SDL_JoystickInstanceID(joystick);
    info.vendor = input_SDL_JoystickGetVendor(joystick);
    info.product = input_SDL_JoystickGetProduct(joystick);
    auto rumble_query = reinterpret_cast<decltype(&SDL_GameControllerHasRumble)>(dlsym(sdl, "SDL_GameControllerHasRumble"));
    info.rumble_support = rumble_query ? static_cast<int>(rumble_query(pad.handle)) : -1;
    const auto name = input_SDL_GameControllerName(pad.handle);
    info.name = name ? name : "SDL game controller";
    char guid[33]{};
    input_SDL_JoystickGetGUIDString(input_SDL_JoystickGetGUID(joystick), guid, sizeof(guid));
    info.descriptor = std::string("sdl:") + guid;
    if (char* mapping = input_SDL_GameControllerMapping(pad.handle)) {
        info.mapping = mapping;
        input_SDL_free(mapping);
    }
    info.axes.clear();
    for (auto entry : {std::make_pair(SDL_CONTROLLER_AXIS_LEFTX, 0), std::make_pair(SDL_CONTROLLER_AXIS_LEFTY, 1),
                       std::make_pair(SDL_CONTROLLER_AXIS_RIGHTX, 11), std::make_pair(SDL_CONTROLLER_AXIS_RIGHTY, 14),
                       std::make_pair(SDL_CONTROLLER_AXIS_TRIGGERLEFT, 17), std::make_pair(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 18)}) {
        if (input_SDL_GameControllerGetBindForAxis(pad.handle, entry.first).bindType != SDL_CONTROLLER_BINDTYPE_NONE) {
            info.axes.push_back({entry.second, entry.second >= 17 ? 0.0f : -1.0f, 1.0f});
            if (entry.second >= 17) info.axes.push_back({entry.second == 17 ? 23 : 22, 0.0f, 1.0f});
        }
    }
    const auto has = [&](SDL_GameControllerButton key) {
        return input_SDL_GameControllerGetBindForButton(pad.handle, key).bindType != SDL_CONTROLLER_BINDTYPE_NONE;
    };
    if (has(SDL_CONTROLLER_BUTTON_DPAD_LEFT) || has(SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) info.axes.push_back({15, -1, 1});
    if (has(SDL_CONTROLLER_BUTTON_DPAD_UP) || has(SDL_CONTROLLER_BUTTON_DPAD_DOWN)) info.axes.push_back({16, -1, 1});
    ++info.generation;
    std::fprintf(stderr, "Firmware controller id=%d number=%d vendor=%04x product=%04x name=%s axes=%zu rumble=%d mapping=%s\n",
        info.id, info.number, info.vendor, info.product, info.name.c_str(), info.axes.size(), info.rumble_support, info.mapping.c_str());
}
static void addGamepad(int index) {
    if (!input_SDL_IsGameController(index)) {
        std::fprintf(stderr, "Unmapped firmware joystick index=%d; no Android gamepad mapping exposed\n", index);
        return;
    }
    auto* handle = input_SDL_GameControllerOpen(index);
    if (!handle) fail("SDL_GameControllerOpen");
    const int id = input_SDL_JoystickInstanceID(input_SDL_GameControllerGetJoystick(handle));
    if (gamepads.count(id)) { input_SDL_GameControllerClose(handle); return; }
    OpenGamepad pad{handle, {}};
    pad.info.number = next_controller_number++;
    auto virtual_query = reinterpret_cast<decltype(&SDL_JoystickIsVirtual)>(dlsym(sdl, "SDL_JoystickIsVirtual"));
    pad.info.virtual_device = virtual_query && virtual_query(index);
    describeGamepad(pad);
    gamepads.emplace(id, std::move(pad));
    controller_events.add(id);
    publishInputDevices();
}
static void initializeInput() {
#define INPUT_LOAD(name) input_##name = function<decltype(&name)>(sdl, #name);
    INPUT_SDL_FUNCTIONS(INPUT_LOAD)
#undef INPUT_LOAD
    const int count = input_SDL_NumJoysticks();
    if (count < 0) fail("SDL_NumJoysticks");
    for (int index = 0; index < count; ++index) addGamepad(index);
}
static void inputDeviceEvent(const SDL_Event& event) {
    const auto now = inputTime();
    if (event.type == SDL_CONTROLLERBUTTONDOWN || event.type == SDL_CONTROLLERBUTTONUP)
        controller_events.button(event.cbutton.which, event.cbutton.button, event.cbutton.state == SDL_PRESSED, now);
    else if (event.type == SDL_CONTROLLERAXISMOTION)
        controller_events.axis(event.caxis.which, event.caxis.axis, event.caxis.value, now);
    else if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
        controller_events.releaseAll(now);
    if (event.type == SDL_CONTROLLERDEVICEADDED) addGamepad(event.cdevice.which);
    else if (event.type == SDL_CONTROLLERDEVICEREMOVED) {
        controller_events.remove(event.cdevice.which, now);
        auto found = gamepads.find(event.cdevice.which);
        if (found != gamepads.end()) {
            input_SDL_GameControllerClose(found->second.handle);
            gamepads.erase(found);
            publishInputDevices();
        }
    } else if (event.type == SDL_CONTROLLERDEVICEREMAPPED) {
        auto found = gamepads.find(event.cdevice.which);
        if (found != gamepads.end()) { describeGamepad(found->second); publishInputDevices(); }
    }
}
static void shutdownInput() {
    for (auto& item : gamepads) input_SDL_GameControllerClose(item.second.handle);
    gamepads.clear();
    publishInputDevices();
}
