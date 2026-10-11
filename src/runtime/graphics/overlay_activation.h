#pragma once
static void (*overlay_original_will_render)(void*);
static int overlay_activation_guard;
static void deferred_overlay_camera_assigned(void* canvas, void* camera) {
    overlay_dirty = 1;
    if (!overlay_count || !camera)
        return;
    for (unsigned i = 0; i < overlay_count; i++)
        if (overlay_canvases[i].canvas == canvas && overlay_canvases[i].root) {
            retain_composite(camera);
            overlay_canvases[i].camera = camera;
            break;
        }
}
static void deferred_overlay_will_render(void* method) {
    overlay_original_will_render(method);
    if (overlay_activation_guard || overlay_mutating || !overlay_count || !alive(world) || !alive(composite))
        return;
    overlay_activation_guard = 1;
    int changed = overlay_dirty;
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
