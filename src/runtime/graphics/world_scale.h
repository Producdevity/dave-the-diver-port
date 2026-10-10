#pragma once
static uint32_t* native_scale_instruction;
static uint32_t atomic_scale_original;
static void* atomic_scale_asset;
static float atomic_scale_value;
static int atomic_scale_active;
static uint32_t* native_guard_instruction;

static int guard_code(uint32_t scale, uint32_t* guard) {
    switch (scale) {
    case 0x52a857c8:
        *guard = 0xbd400d21;
        return 1;
    case 0x52a85908:
        *guard = 0xbd400d21;
        return 1;
    case 0x52a84908:
        *guard = 0xbd400d21;
        return 1;
    default:
        return 0;
    }
}
static int patch_scale(uint32_t value) {
    uint32_t guard;
    if (!native_scale_instruction || !native_guard_instruction || !guard_code(value, &guard))
        return 0;
    uint32_t before_guard = *native_guard_instruction, before_scale = *native_scale_instruction;
    if (before_guard != 0xbd400d21 && before_guard != 0x1e2e1001 && before_guard != 0x1e2c1001 &&
        before_guard != 0xbd448121)
        return 0;
    uint32_t unused;
    if (!guard_code(before_scale, &unused))
        return 0;
    long page_size = sysconf(_SC_PAGESIZE);
    void* page = (void*)((uintptr_t)native_scale_instruction & ~((uintptr_t)page_size - 1));
    if (((uintptr_t)native_guard_instruction & ~((uintptr_t)page_size - 1)) != (uintptr_t)page)
        return 0;
    if (mprotect(page, page_size, PROT_READ | PROT_WRITE))
        return 0;
    *native_scale_instruction = value;
    *native_guard_instruction = guard;
    __builtin___clear_cache((char*)page, (char*)page + page_size);
    if (mprotect(page, page_size, PROT_READ | PROT_EXEC))
        _exit(91);
    return 1;
}
static int native_scale(int remember) {
    void* module = graphics_module("libil2cpp.so");
    API(void*, class_get_method_from_name, (void*, const char*, int));
    void* resolution = klass("", "CameraResolution", "Assembly-CSharp");
    void* method = resolution ? class_get_method_from_name(resolution, "UpdateRenderScale", 0) : NULL;
    if (!method)
        return 0;
    void* late = class_get_method_from_name(resolution, "LateUpdate", 0);
    if (!late)
        return 0;
    uint32_t* guard = (uint32_t*)((char*)*(void**)late + 0xc8);
    uint32_t* pool = (uint32_t*)((char*)*(void**)late - 0x6cb9680 + 0x22a7480);
    if (guard[-2] != 0xd0fdaf69 || guard[-1] != 0xf945f508 || *pool != 0x3ecccccd)
        return 0;
    if (*guard != 0xbd400d21 && *guard != 0x1e2e1001 && *guard != 0x1e2c1001 && *guard != 0xbd448121)
        return 0;
    native_guard_instruction = guard;
    native_scale_instruction = (uint32_t*)((char*)*(void**)method + 0x58);
    uint32_t original = *native_scale_instruction;
    if (original != 0x52a857c8 && original != 0x52a85908) {
        fprintf(stderr, "COMPOSITE unexpected CameraResolution scale instruction\n");
        return 0;
    }
    void* asset = call(NULL, find_class("GraphicsSettings"), "get_currentRenderPipeline", 0, NULL);
    double scale = 0;
    if (!asset || !number(asset, "renderScale", 'f', &scale))
        return 0;
    if (original != 0x52a85908 && !patch_scale(0x52a85908))
        return 0;
    if (remember) {
        retain_composite(asset);
        atomic_scale_asset = asset;
        atomic_scale_value = (float)scale;
        atomic_scale_original = original;
        atomic_scale_active = 1;
    }
    scalar(asset, "renderScale", 1.0f);
    double after = 0;
    if (!number(asset, "renderScale", 'f', &after) || after != 1)
        return 0;
    fprintf(stderr, "COMPOSITE native render scale previous=%g failures=%d\n", scale, failures);
    return !failures;
}

static void restore_atomic_scale(void) {
    if (!atomic_scale_active)
        return;
    if (alive(atomic_scale_asset))
        scalar(atomic_scale_asset, "renderScale", atomic_scale_value);
    if (!patch_scale(atomic_scale_original))
        _exit(91);
    atomic_scale_active = 0;
    atomic_scale_asset = NULL;
    fprintf(stderr, "COMPOSITE native render scale restored failures=%d\n", failures);
}
#pragma once
static void* scaled_world_asset;
static float scaled_world_previous_scale;
static uint32_t scaled_world_previous_instruction;
static int scaled_world_previous_composite;
static void scaled_world_restore(void) {
    if (!native_scaled_world_active)
        return;
    native_scaled_world_active = 0;
    if (alive(world) && alive(target))
        set(world, "targetTexture", target);
    if (alive(composite))
        boolean(composite, "enabled", scaled_world_previous_composite);
    if (alive(scaled_world_asset))
        scalar(scaled_world_asset, "renderScale", scaled_world_previous_scale);
    if (!patch_scale(scaled_world_previous_instruction))
        _exit(91);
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
        !atomic_scale_active || !native_scale_instruction) {
        fprintf(stderr, "NATIVE SCALED WORLD rejected state\n");
        return;
    }
    if (call(world, NULL, "get_targetTexture", 0, NULL) != target || *native_scale_instruction != 0x52a85908) {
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
    scaled_world_previous_instruction = *native_scale_instruction;
    scaled_world_previous_composite = enabled;
    if (!patch_scale(0x52a84908)) {
        scaled_world_asset = NULL;
        return;
    }
    native_scaled_world_active = 1;
    scalar(asset, "renderScale", 0.5f);
    set(world, "targetTexture", NULL);
    boolean(composite, "enabled", 0);
    double after = 0;
    if (failures || !number(asset, "renderScale", 'f', &after) || after != 0.5 ||
        call(world, NULL, "get_targetTexture", 0, NULL)) {
        scaled_world_restore();
        return;
    }
    fprintf(stderr, "NATIVE SCALED WORLD enabled=1 scale=%.2f overlays=%u text_native=1 failures=%d\n", after,
            remaining, failures);
}
