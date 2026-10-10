#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
void* dave_jni_vm(void);
void dave_jni_set_apk_directory(const char* directory);
bool dave_jni_load_libraries(const char* directory);
void dave_jni_init(void* address);
void* dave_jni_native_window(void* env, void* surface);
void dave_android_prepare_surface(void);
bool dave_android_start_renderer(void);
void dave_android_push_frame(void);
void dave_android_pop_frame(void);
bool dave_android_render_frame(void);
void dave_android_stop_renderer(void (*release_graphics)(void));
bool dave_android_poll_ui(bool initialized, void (*after_jobs)(void));
void dave_android_stop_workers(void);
const char* dave_android_asset_root(void);
bool dave_android_billing_unavailable(void);
void dave_android_memory_usage_changed(int level);
#ifdef __cplusplus
}
#endif
