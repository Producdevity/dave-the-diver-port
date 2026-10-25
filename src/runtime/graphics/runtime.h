#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
void dave_camera_install(void* (*lookup)(const char*));
void dave_camera_poll(unsigned frame);
void dave_camera_shutdown(void);
void dave_graphics_ui_created(void);
void* dave_graphics_hook_checked(uintptr_t, const uint32_t*, void*);
void dave_graphics_native_install(uintptr_t);
int dave_graphics_gameplay_scene(void);
#ifdef __cplusplus
}
#endif
