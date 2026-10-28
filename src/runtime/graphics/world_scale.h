#pragma once
#include "world_scale_policy.h"
static DaveWorldScaleState world_scale_policy;
static void* native_resolution;
static void* native_resolution_field;
static void* atomic_scale_asset;
static float atomic_scale_value;
static float atomic_resolution_value;
static int atomic_scale_active;

static int resolution_scale(float* value, int write) {
    if (!native_resolution || !native_resolution_field || !alive(native_resolution))
        return 0;
    void* module = graphics_module("libil2cpp.so");
    API(void, field_get_value, (void*, void*, void*));
    API(void, field_set_value, (void*, void*, void*));
    if (write) {
        if (!isfinite(*value) || *value < 1 || *value > 100)
            return 0;
        field_set_value(native_resolution, native_resolution_field, value);
    }
    float result = 0;
    field_get_value(native_resolution, native_resolution_field, &result);
    if (!isfinite(result) || result < 1 || result > 100 || (write && result != *value))
        return 0;
    *value = result;
    return 1;
}

static int native_scale(void) {
    if (atomic_scale_active)
        return 0;
    void* module = graphics_module("libil2cpp.so");
    API(void*, class_get_type, (void*));
    API(void*, type_get_object, (void*));
    API(void*, class_get_field_from_name, (void*, const char*));
    API(size_t, field_get_offset, (void*));
    void* resolution = klass("", "CameraResolution", "Assembly-CSharp");
    if (!resolution)
        return 0;
    void* field = class_get_field_from_name(resolution, "m_RenderScale");
    if (!field || field_get_offset(field) != 0x68)
        return 0;
    void* main = call(NULL, klass("UnityEngine", "Camera", "UnityEngine.CoreModule"), "get_main", 0, NULL);
    unsigned char no = 0;
    void* args[] = {type_get_object(class_get_type(resolution)), &no};
    void* array = call(NULL, find_class("Object"), "FindObjectsOfType", 2, args);
    if (!main || !array)
        return 0;
    size_t count = *(size_t*)((char*)array + 24);
    if (!count || count > 16)
        return 0;
    void* owner = NULL;
    for (size_t i = 0; i < count; i++) {
        void* candidate = ((void**)((char*)array + 32))[i];
        if (call(candidate, NULL, "get_MainCamera", 0, NULL) != main)
            continue;
        if (owner)
            return 0;
        owner = candidate;
    }
    void* asset = call(NULL, find_class("GraphicsSettings"), "get_currentRenderPipeline", 0, NULL);
    double scale = 0;
    if (!owner || !asset || !number(asset, "renderScale", 'f', &scale) || !isfinite(scale) ||
        scale < 0.01 || scale > 1 || failures)
        return 0;
    native_resolution = owner;
    native_resolution_field = field;
    float previous = 0;
    if (!resolution_scale(&previous, 0)) {
        native_resolution = NULL;
        native_resolution_field = NULL;
        return 0;
    }
    retain_composite(asset);
    retain_composite(owner);
    atomic_scale_asset = asset;
    atomic_scale_value = (float)scale;
    atomic_resolution_value = previous;
    if (!dave_world_scale_begin(&world_scale_policy, atomic_scale_value, previous))
        return 0;
    atomic_scale_active = 1;
    // CameraResolution stores a percentage; the world target controls scene resolution.
    float percent = 100;
    if (!resolution_scale(&percent, 1))
        return 0;
    scalar(asset, "renderScale", 1.0f);
    double after = 0;
    if (!number(asset, "renderScale", 'f', &after) || after != 1)
        return 0;
    dave_world_scale_applied(&world_scale_policy, 1, 100);
    fprintf(stderr, "COMPOSITE native render scale previous=%g failures=%d\n", scale, failures);
    return !failures;
}

static void preserve_world_scale(void) {
    if (!native_scaled_world_active || !atomic_scale_active || !alive(atomic_scale_asset))
        return;
    void* asset = call(NULL, find_class("GraphicsSettings"), "get_currentRenderPipeline", 0, NULL);
    double scale = 0;
    float percent = 0;
    if (asset == atomic_scale_asset && number(asset, "renderScale", 'f', &scale) &&
        resolution_scale(&percent, 0) && dave_world_scale_observe(&world_scale_policy, (float)scale, percent)) {
        atomic_scale_value = world_scale_policy.scale;
        atomic_resolution_value = world_scale_policy.percent;
    }
}

static void restore_atomic_scale(void) {
    if (!atomic_scale_active)
        return;
    if (alive(atomic_scale_asset))
        scalar(atomic_scale_asset, "renderScale", atomic_scale_value);
    if (alive(native_resolution) && !resolution_scale(&atomic_resolution_value, 1))
        _exit(91);
    atomic_scale_active = 0;
    atomic_scale_asset = NULL;
    native_resolution = NULL;
    native_resolution_field = NULL;
    fprintf(stderr, "COMPOSITE native render scale restored failures=%d\n", failures);
}
static void* scaled_world_asset;
static float scaled_world_previous_scale;
static float scaled_world_previous_resolution;
static int scaled_world_previous_composite;
static void scaled_world_restore(void) {
    if (!native_scaled_world_active)
        return;
    preserve_world_scale();
    native_scaled_world_active = 0;
    if (alive(world) && alive(target))
        set(world, "targetTexture", target);
    if (alive(composite))
        boolean(composite, "enabled", scaled_world_previous_composite);
    if (alive(scaled_world_asset))
        scalar(scaled_world_asset, "renderScale", scaled_world_previous_scale);
    if (alive(native_resolution) && !resolution_scale(&scaled_world_previous_resolution, 1))
        _exit(91);
    dave_world_scale_applied(&world_scale_policy, scaled_world_previous_scale, scaled_world_previous_resolution);
    scaled_world_asset = NULL;
    fprintf(stderr, "NATIVE SCALED WORLD restored failures=%d\n", failures);
}
static void scaled_world_option(int on) {
    if (!on) {
        scaled_world_restore();
        return;
    }
    if (native_scaled_world_active)
        return;
    if (!modified || !overlay_count || !world_list || !alive(world) || !alive(composite) || !alive(target) ||
        !atomic_scale_active || !native_resolution) {
        fprintf(stderr, "NATIVE SCALED WORLD rejected state\n");
        return;
    }
    float current_percent = 0;
    if (call(world, NULL, "get_targetTexture", 0, NULL) != target ||
        !resolution_scale(&current_percent, 0) || current_percent != 100) {
        fprintf(stderr, "NATIVE SCALED WORLD rejected target/scale\n");
        return;
    }
    for (unsigned i = 0; i < overlay_count; i++)
        if (overlay_canvases[i].root && !overlay_canvases[i].deferred) {
            double mode = 0;
            if (!number(overlay_canvases[i].canvas, "renderMode", 'i', &mode) || mode != 0) {
                fprintf(stderr, "NATIVE SCALED WORLD rejected UI\n");
                return;
            }
        }
    int n = list_count(world_list);
    if (n < 1 || n > 32)
        return;
    unsigned remaining = 0;
    for (int i = 0; i < n; i++) {
        void* c = item(world_list, i);
        double mask = 0, enabled = 0;
        if (!c || !number(c, "isActiveAndEnabled", 'b', &enabled) || !number(c, "cullingMask", 'i', &mask))
            return;
        if (enabled) {
            if (i >= world_prefix && mask != 0 && mask != (double)(1u << 30)) {
                fprintf(stderr, "NATIVE SCALED WORLD rejected active camera mask=%.0f\n", mask);
                return;
            }
            remaining++;
        }
    }
    void* asset = call(NULL, find_class("GraphicsSettings"), "get_currentRenderPipeline", 0, NULL);
    double scale = 0, enabled = 0;
    if (!asset || !number(asset, "renderScale", 'f', &scale) || scale != 1 ||
        !number(composite, "enabled", 'b', &enabled) || failures)
        return;
    scaled_world_asset = asset;
    scaled_world_previous_scale = scale;
    scaled_world_previous_resolution = current_percent;
    scaled_world_previous_composite = enabled;
    native_scaled_world_active = 1;
    float percent = atomic_resolution_value;
    if (!resolution_scale(&percent, 1)) {
        scaled_world_restore();
        return;
    }
    scalar(asset, "renderScale", atomic_scale_value);
    set(world, "targetTexture", NULL);
    boolean(composite, "enabled", 0);
    double after = 0;
    if (failures || !number(asset, "renderScale", 'f', &after) || (float)after != atomic_scale_value ||
        call(world, NULL, "get_targetTexture", 0, NULL)) {
        scaled_world_restore();
        return;
    }
    dave_world_scale_applied(&world_scale_policy, atomic_scale_value, percent);
    fprintf(stderr, "NATIVE SCALED WORLD enabled=1 scale=%.2f overlays=%u text_native=1 failures=%d\n", after,
            remaining, failures);
}
