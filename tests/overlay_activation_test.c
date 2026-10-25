#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct Canvas { void* camera; int active; };
static struct Canvas root, child, deferred, other;
static int first_camera, second_camera, unrelated_camera;
static void *world, *composite, *stack[32];
static int stack_count, native_scaled_world_active, overlay_mutating, failures;
static uint64_t overlay_revision, overlay_applied_revision;
static struct { void *canvas, *camera; int root, deferred; } overlay_canvases[128];
static unsigned overlay_count, retained, render_calls, restores, captures, scaled_restores;
static int reject_capture;
static void* restored_camera;
static void (*during_capture)(void);

static int alive(void* object) { return object != NULL; }
static int number(void* object, const char* name, char type, double* value) {
    assert(!strcmp(name, "isActiveAndEnabled") && type == 'b');
    *value = ((struct Canvas*)object)->active;
    return 1;
}
static void* call(void* object, void* type, const char* name, int count, void** arguments) {
    assert(!type && !strcmp(name, "get_worldCamera") && !count && !arguments);
    return ((struct Canvas*)object)->camera;
}
static void retain_overlay(void* camera) { assert(camera); retained++; }
static void original_will_render(void* method) { assert(!method); render_calls++; }
static void scaled_world_restore(void) { native_scaled_world_active = 0; scaled_restores++; }
static void scaled_world_option(int on) { assert(on); native_scaled_world_active = 1; }
static void record_canvases(void) {
    overlay_count = 3;
    overlay_canvases[0].canvas = &root;
    overlay_canvases[0].camera = root.camera;
    overlay_canvases[0].root = 1;
    overlay_canvases[1].canvas = &child;
    overlay_canvases[1].camera = child.camera;
    overlay_canvases[2].canvas = &deferred;
    overlay_canvases[2].camera = deferred.camera;
    overlay_canvases[2].root = 1;
    overlay_canvases[2].deferred = !deferred.active;
}
static void restore_ui_overlay(void) {
    root.camera = overlay_canvases[0].camera;
    restored_camera = root.camera;
    overlay_count = 0;
    restores++;
}
static void overlay_ui_cameras(void) {
    uint64_t revision = overlay_revision;
    captures++;
    if (reject_capture) { failures++; return; }
    record_canvases();
    if (during_capture) during_capture();
    overlay_applied_revision = revision;
}
static void* dave_graphics_hook_checked(uintptr_t address, const uint32_t* words, void* hook) {
    (void)address; (void)words; (void)hook;
    return original_will_render;
}

#include "../src/runtime/graphics/overlay_activation.h"

static void assign(struct Canvas* canvas, void* camera) {
    void* previous = overlay_previous_camera(canvas);
    canvas->camera = camera;
    deferred_overlay_camera_assigned(canvas, previous, camera);
}
static void reset(void) {
    root = (struct Canvas){&first_camera, 1};
    child = root;
    deferred = (struct Canvas){&second_camera, 0};
    other = (struct Canvas){&unrelated_camera, 1};
    world = &first_camera; composite = &second_camera;
    stack[0] = &first_camera; stack[1] = &second_camera; stack_count = 2;
    native_scaled_world_active = 1;
    overlay_mutating = failures = reject_capture = 0;
    overlay_revision = overlay_applied_revision = 0;
    retained = render_calls = restores = captures = scaled_restores = 0;
    overlay_activation_guard = 0;
    overlay_original_will_render = original_will_render;
    restored_camera = NULL; during_capture = NULL;
    memset(overlay_canvases, 0, sizeof overlay_canvases);
    record_canvases();
}
static void change_during_capture(void) {
    during_capture = NULL;
    assign(&root, &second_camera);
}
int main(void) {
    reset();
    dave_graphics_ui_created();
    assert(overlay_revision == 1);
    deferred_overlay_will_render(NULL);
    assert(captures == 1 && restores == 1 && overlay_applied_revision == overlay_revision);
    deferred_overlay_will_render(NULL);
    assert(captures == 1);
    reset(); overlay_mutating = 1;
    dave_graphics_ui_created();
    assert(!overlay_revision);
    overlay_mutating = 0; overlay_count = 0;
    dave_graphics_ui_created();
    assert(!overlay_revision);

    reset();
    for (unsigned i = 0; i < 10000; i++) {
        assign(&root, &first_camera);
        assign(&other, &unrelated_camera);
        deferred_overlay_will_render(NULL);
    }
    assert(!overlay_revision && !retained && !restores && !captures && render_calls == 10000);

    reset(); assign(&root, &second_camera); assign(&root, &second_camera);
    assert(overlay_revision == 1 && retained == 1);
    deferred_overlay_will_render(NULL);
    assert(restores == 1 && captures == 1 && restored_camera == &second_camera);
    assert(overlay_applied_revision == overlay_revision && native_scaled_world_active);
    deferred_overlay_will_render(NULL); assert(restores == 1);

    reset(); assign(&root, NULL);
    assert(overlay_revision == 1 && !retained && !overlay_canvases[0].camera);
    deferred_overlay_will_render(NULL);
    assert(!restored_camera && overlay_applied_revision == overlay_revision);

    reset(); assign(&other, &first_camera);
    assert(overlay_revision == 1 && !retained);
    reset(); other.camera = &first_camera; assign(&other, &unrelated_camera);
    assert(overlay_revision == 1);
    reset(); other.camera = &first_camera; assign(&other, &first_camera);
    assert(overlay_revision == 1);
    reset(); assign(&child, &unrelated_camera);
    assert(overlay_revision == 1 && !retained);

    reset(); overlay_mutating = 1;
    assert(!overlay_previous_camera(&root));
    assign(&root, &second_camera); assign(&other, &first_camera);
    assert(!overlay_revision && !retained);
    overlay_mutating = 0;
    reset(); deferred_overlay_camera_assigned(NULL, &first_camera, &second_camera);
    assert(!overlay_revision);

    reset(); deferred.active = 1;
    deferred_overlay_will_render(NULL);
    assert(restores == 1 && captures == 1 && native_scaled_world_active);
    deferred_overlay_will_render(NULL); assert(restores == 1);

    reset(); assign(&root, &unrelated_camera); during_capture = change_during_capture;
    deferred_overlay_will_render(NULL);
    assert(restores == 1 && overlay_revision == 2 && overlay_applied_revision == 1);
    deferred_overlay_will_render(NULL);
    assert(restores == 2 && overlay_applied_revision == 2 && restored_camera == &second_camera);

    reset(); assign(&root, &second_camera); reject_capture = 1;
    deferred_overlay_will_render(NULL);
    assert(restores == 1 && failures && overlay_revision == 1 && !overlay_applied_revision);
    puts("overlay activation: unchanged assignments, discovery, null, deferred activation and pending generations passed");
    return 0;
}
