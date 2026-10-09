#pragma once
#include <vector>
#include <cstdint>
#include <array>
#include <string>
struct DaveLocale { std::string language, country; };
std::vector<DaveLocale> dave_preferred_locales();
struct DaveInputAxis {
    int axis;
    float minimum, maximum;
};
struct DaveInputDevice {
    int id, number, vendor, product, generation = 0;
    bool virtual_device = false;
    int rumble_support = -1;
    std::string name, descriptor, mapping;
    std::vector<DaveInputAxis> axes;
};
std::vector<DaveInputDevice> dave_input_devices();
struct DaveInputEvent {
    bool motion = false;
    int device = 0, source = 0, action = 0, code = 0;
    int64_t down = 0, time = 0;
    std::array<float, 32> axes{};
};
std::vector<DaveInputEvent> dave_input_events();
struct DaveDisplayMode {
    int id, width, height;
    float refresh_rate;
};
struct DaveDisplayInfo {
    int id = -1;
    DaveDisplayMode current{};
    std::vector<DaveDisplayMode> modes;
    int connected_displays = 0;
};
DaveDisplayInfo dave_graphics_display();
extern "C" {
void dave_graphics_init();
int dave_sensor_count();
void dave_graphics_shutdown();
void dave_graphics_release_thread();
bool dave_graphics_poll();
void* dave_graphics_window();
void* dave_graphics_lookup(const char*);
void dave_graphics_size(int*, int*);
bool dave_graphics_fullscreen();
void dave_graphics_keep_awake(bool);
bool dave_graphics_pointer(const uint32_t*, int, int, int, int);
void* dave_jni_native_window(void*, void*);
}
