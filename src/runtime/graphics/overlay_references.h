#pragma once
static struct {
    void* object;
    uintptr_t handle;
} overlay_roots[192];
static unsigned overlay_root_count;

static void retain_overlay(void* object) {
    if (!object)
        return;
    for (unsigned i = 0; i < overlay_root_count; i++)
        if (overlay_roots[i].object == object)
            return;
    if (overlay_root_count == 192)
        _exit(91);
    void* module = graphics_module("libil2cpp.so");
    API(uintptr_t, gchandle_new, (void*, unsigned char));
    uintptr_t handle = gchandle_new(object, 0);
    if (!handle)
        _exit(91);
    overlay_roots[overlay_root_count].object = object;
    overlay_roots[overlay_root_count++].handle = handle;
}

static void release_overlay(void) {
    void* module = graphics_module("libil2cpp.so");
    API(void, gchandle_free, (uintptr_t));
    while (overlay_root_count) {
        unsigned i = --overlay_root_count;
        uintptr_t handle = overlay_roots[i].handle;
        overlay_roots[i].object = NULL;
        overlay_roots[i].handle = 0;
        gchandle_free(handle);
    }
}
