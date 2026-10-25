#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void* objects[256];
static unsigned allocations, releases;
static uintptr_t next_handle;
static void* handles[8192];
static void* graphics_module(const char* name) {
    assert(!strcmp(name, "libil2cpp.so"));
    return handles;
}
static uintptr_t mock_gchandle_new(void* object, unsigned char pinned) {
    assert(object && !pinned && next_handle + 1 < 8192);
    handles[++next_handle] = object;
    allocations++;
    return next_handle;
}
static void mock_gchandle_free(uintptr_t handle) {
    assert(handle && handle <= next_handle && handles[handle]);
    handles[handle] = NULL;
    releases++;
}
#define API(ret, name, args) ret(*name) args = mock_##name; (void)module
#include "../src/runtime/graphics/overlay_references.h"

int main(void) {
    release_overlay();
    retain_overlay(NULL);
    assert(!allocations && !overlay_root_count);

    uintptr_t world = mock_gchandle_new(&objects[255], 0);
    for (unsigned generation = 0; generation < 32; generation++) {
        unsigned before = allocations;
        for (unsigned i = 0; i < 128; i++) {
            retain_overlay(&objects[i]);
            retain_overlay(&objects[i]);
        }
        retain_overlay(&objects[255]);
        assert(overlay_root_count == 129 && allocations == before + 129);
        for (unsigned i = 0; i < overlay_root_count; i++)
            assert(handles[overlay_roots[i].handle] == overlay_roots[i].object);
        release_overlay();
        assert(!overlay_root_count && allocations == releases + 1);
        assert(handles[world] == &objects[255]);
        release_overlay();
        assert(allocations == releases + 1);
        for (unsigned i = 0; i < 192; i++)
            assert(!overlay_roots[i].object && !overlay_roots[i].handle);
    }
    for (unsigned i = 0; i < 192; i++)
        retain_overlay(&objects[i]);
    assert(overlay_root_count == 192);
    release_overlay();
    mock_gchandle_free(world);
    assert(allocations == releases);
    puts("PASS overlay generations, duplicate references, independent world ownership and idempotent release");
}
