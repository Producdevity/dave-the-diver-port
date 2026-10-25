#pragma once
static void (*overlay_original_will_render)(void*);
static int overlay_activation_guard;
void dave_graphics_ui_created(void) {
    if (overlay_count && !overlay_mutating)
        overlay_revision++;
}
static int overlay_controls_camera(void* camera) {
    if (!camera)
        return 0;
    for (int i = 0; i < stack_count; i++)
        if (stack[i] == camera)
            return 1;
    return 0;
}
static void* overlay_previous_camera(void* canvas) {
    if (!canvas || overlay_mutating || !overlay_count)
        return NULL;
    for (unsigned i = 0; i < overlay_count; i++)
        if (overlay_canvases[i].canvas == canvas)
            return overlay_canvases[i].camera;
    return call(canvas, NULL, "get_worldCamera", 0, NULL);
}
static void deferred_overlay_camera_assigned(void* canvas, void* previous, void* camera) {
    if (overlay_mutating || !overlay_count || !canvas)
        return;
    for (unsigned i = 0; i < overlay_count; i++)
        if (overlay_canvases[i].canvas == canvas) {
            if (overlay_canvases[i].camera == camera)
                return;
            if (overlay_canvases[i].root) {
                if (camera)
            retain_overlay(camera);
                overlay_revision++;
            } else if (overlay_controls_camera(previous) || overlay_controls_camera(camera))
                overlay_revision++;
            overlay_canvases[i].camera = camera;
            return;
        }
    if (overlay_controls_camera(previous) || overlay_controls_camera(camera))
        overlay_revision++;
}
static void deferred_overlay_will_render(void* method) {
    overlay_original_will_render(method);
    if (overlay_activation_guard || overlay_mutating || !overlay_count || !alive(world) || !alive(composite))
        return;
    overlay_activation_guard = 1;
    int changed = overlay_revision != overlay_applied_revision;
    for (unsigned i = 0; !changed && i < overlay_count; i++)
        if (overlay_canvases[i].root && overlay_canvases[i].deferred) {
            double active = 0;
            if (!alive(overlay_canvases[i].canvas) ||
                !number(overlay_canvases[i].canvas, "isActiveAndEnabled", 'b', &active) || active)
                changed = 1;
        }
    if (changed) {
        int scaled = native_scaled_world_active;
        scaled_world_restore();
        restore_ui_overlay();
        fprintf(stderr, "UI OVERLAY deferred activation restore failures=%d\n", failures);
        if (!failures) {
            overlay_ui_cameras();
            if (scaled && overlay_count)
                scaled_world_option(1);
        }
    }
    overlay_activation_guard = 0;
}
static void install_deferred_overlay(uintptr_t base) {
    if (overlay_original_will_render)
        return;
    const uint32_t words[] = { 0xf81e0ffe, 0xa9014ff4, 0xb00094d3, 0x900052b4 };
    overlay_original_will_render = dave_graphics_hook_checked(base + 0xc9964c0, words, deferred_overlay_will_render);
    fprintf(stderr, "UI OVERLAY deferred activation hook checked=1\n");
}
