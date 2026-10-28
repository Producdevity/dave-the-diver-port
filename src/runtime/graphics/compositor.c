#define _GNU_SOURCE
#include "runtime.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <unistd.h>
#include <math.h>
static void* (*managed_lookup)(const char*);
static void* graphics_module(const char* name) {
    (void)name;
    return &managed_lookup;
}
static void* graphics_symbol(void* module, const char* name) {
    (void)module;
    return managed_lookup(name);
}
#define API(ret, name, args)                                                                                           \
    static _Atomic(void*) cached_##name;                                                                               \
    ret(*name) args = atomic_load_explicit(&cached_##name, memory_order_acquire);                                      \
    if (!name) {                                                                                                       \
        name = graphics_symbol(module, "il2cpp_" #name);                                                               \
        if (!name)                                                                                                     \
            _exit(91);                                                                                                 \
        atomic_store_explicit(&cached_##name, (void*)name, memory_order_release);                                      \
    }
static int native_scaled_world_active;
static uint64_t overlay_revision, overlay_applied_revision;
static int overlay_mutating;
static void install_deferred_overlay(uintptr_t);
static void* overlay_previous_camera(void*);
static void deferred_overlay_camera_assigned(void*, void*, void*);
#include "objects.h"
#include "ui_target.h"
#include "overlay.h"
#include "world_scale.h"
#include "camera_quality.h"
#include "overlay_activation.h"
static void (*original_camera_assign)(void*, void*, void*);
static void camera_assign(void* canvas, void* camera, void* info) {
    int observe = !overlay_mutating && overlay_count;
    void* previous = observe ? overlay_previous_camera(canvas) : NULL;
    original_camera_assign(canvas, camera, info);
    if (observe && !overlay_mutating)
        deferred_overlay_camera_assigned(canvas, previous, camera);
}
static void (*original_render)(void*, void*, void*);
static void render(void* context, void* camera, void* method) {
    if (native_scaled_world_active && camera == world) {
        original_render(context, camera, method);
        return;
    }
    if (modified && camera == world && world_list) {
        int *count = (int*)((char*)world_list + composite_list_size_offset), n = *count;
        void* array = *(void**)((char*)world_list + composite_list_array_offset);
        if (n < 0 || n > 32 || !array || *(size_t*)((char*)array + 24) < (size_t)n)
            _exit(91);
        *count = world_prefix;
        original_render(context, camera, method);
        if (*count != world_prefix || *(void**)((char*)world_list + composite_list_array_offset) != array)
            _exit(91);
        *count = n;
        return;
    }
    original_render(context, camera, method);
}
static void install_composite_render_hook(void) {
    if (original_render)
        return;
    void* module = graphics_module("libil2cpp.so");
    API(void*, class_get_method_from_name, (void*, const char*, int));
    void* urp =
        klass("UnityEngine.Rendering.Universal", "UniversalRenderPipeline", "Unity.RenderPipelines.Universal.Runtime");
    void* entry = urp ? class_get_method_from_name(urp, "RenderCameraStack", 2) : NULL;
    if (!entry)
        _exit(91);
    const uint32_t render_words[] = {0xd10583ff, 0xa9107bfd, 0xa9116ffc, 0xa91267fa};
    original_render = dave_graphics_hook_checked(*(uintptr_t*)entry, render_words, render);
    uintptr_t base = *(uintptr_t*)entry - 0xc45a880;
    const uint32_t assign_words[] = {0xf81d0ffe, 0xa90157f6, 0xa9024ff4, 0xd00094d3};
    original_camera_assign = dave_graphics_hook_checked(base + 0xc995df8, assign_words, camera_assign);
    install_deferred_overlay(base);
}
static void detach(void) {
    failures = 0;
    scaled_world_restore();
    renderer_features("features-restore");
    restore_ui_overlay();
    effects_options("effects-restore");
    ui_target_option(1);
    restore();
    restore_atomic_scale();
    release_composite_roots();
    composite_renderer_index = -1;
}
void dave_camera_install(void* (*lookup)(const char*)) { managed_lookup = lookup; }
void dave_camera_shutdown(void) {
    if (world || atomic_scale_active)
        detach();
}
void dave_camera_poll(unsigned frame) {
    static int gameplay;
    static unsigned next_attempt;
    if (frame % 30 == 0 || !world)
        gameplay = dave_graphics_gameplay_scene();
    if (!gameplay) {
        if (world)
            detach();
        return;
    }
    failures = 0;
    int reattaching = 0;
    if (world) {
        void* main = call(NULL, camera_class, "get_main", 0, NULL);
        int valid = main == view_camera && alive(view_camera) && alive(world) && alive(composite) && alive(target) &&
                    alive(canvas_go) && alive(image_go) && alive(atomic_scale_asset);
        if (valid) {
            double active = 0;
            valid = number(world, "isActiveAndEnabled", 'b', &active) && active;
            int count = list_count(world_list);
            valid = valid && count == stack_count;
            for (int i = 0; valid && i < count; i++)
                valid = item(world_list, i) == stack[i] && alive(stack[i]);
            valid = valid &&
                    call(world, NULL, "get_targetTexture", 0, NULL) == (native_scaled_world_active ? NULL : target);
        }
        valid = valid &&
                call(NULL, find_class("GraphicsSettings"), "get_currentRenderPipeline", 0, NULL) == atomic_scale_asset;
        if (valid && !failures) {
            preserve_world_scale();
            if (!native_scaled_world_active && frame % 30 == 0)
                scaled_world_option(1);
            if (!overlay_count && frame % 60 == 0) {
                overlay_ui_cameras();
                if (overlay_count)
                    renderer_features("features-ui-blur");
            }
            return;
        }
        detach();
        reattaching = 1;
        next_attempt = frame + 10;
    }
    if (!reattaching) {
        if (frame < next_attempt)
            return;
        next_attempt = frame + 60;
    }
    if (!native_scale()) {
        restore_atomic_scale();
        release_composite_roots();
        return;
    }
    camera_class = klass("UnityEngine", "Camera", "UnityEngine.CoreModule");
    data_class = find_class("UniversalAdditionalCameraData");
    object_class = find_class("Object");
    if (!camera_class || !data_class || !object_class) {
        detach();
        return;
    }
    separate();
    if (!world || !modified || failures) {
        detach();
        return;
    }
    ui_target_option(0);
    if (failures) {
        detach();
        return;
    }
    overlay_ui_cameras();
    if (overlay_count)
        renderer_features("features-ui-blur");
    scaled_world_option(1);
    fprintf(stderr, "Display compositor attached frame=%u native=%dx%d\n", frame, output_width, output_height);
}
