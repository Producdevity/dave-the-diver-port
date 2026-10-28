#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct Resolution { unsigned char header[0x68]; float percent; int alive; void* camera; };
static struct Resolution first, second;
static struct { unsigned char header[24]; size_t count; void* items[16]; } resolutions;
static struct { float scale; int enabled; } pipeline;
static int main_camera, field, field_offset, retained, reject_pipeline_write, failures;
static void *native_target, *world, *target, *composite, *world_list;
static int native_scaled_world_active, modified, world_prefix;
static unsigned overlay_count;
static struct { int root, deferred; void* canvas; } overlay_canvases[16];
#define API(result, name, arguments)

static void* graphics_module(const char* name) { (void)name; return &pipeline; }
static void* klass(const char* space, const char* name, const char* assembly) {
    (void)space; (void)name; (void)assembly; return &field;
}
static void* find_class(const char* name) { (void)name; return &field; }
static void* class_get_type(void* type) { return type; }
static void* type_get_object(void* type) { return type; }
static void* class_get_field_from_name(void* type, const char* name) {
    assert(type == &field && !strcmp(name, "m_RenderScale")); return &field;
}
static size_t field_get_offset(void* member) { assert(member == &field); return field_offset; }
static void field_get_value(void* object, void* member, void* value) {
    assert(member == &field); *(float*)value = ((struct Resolution*)object)->percent;
}
static void field_set_value(void* object, void* member, void* value) {
    assert(member == &field); ((struct Resolution*)object)->percent = *(float*)value;
}
static int alive(void* object) {
    if (object == &first || object == &second) return ((struct Resolution*)object)->alive;
    return object != NULL;
}
static void retain_composite(void* object) { assert(object); retained++; }
static void* call(void* object, void* type, const char* method, int count, void** arguments) {
    (void)type; (void)count; (void)arguments;
    if (!strcmp(method, "get_main")) return &main_camera;
    if (!strcmp(method, "FindObjectsOfType")) return &resolutions;
    if (!strcmp(method, "get_MainCamera")) return ((struct Resolution*)object)->camera;
    if (!strcmp(method, "get_currentRenderPipeline")) return &pipeline;
    if (!strcmp(method, "get_targetTexture")) return native_target;
    assert(0); return NULL;
}
static int number(void* object, const char* name, char type, double* value) {
    (void)object; (void)type;
    if (!strcmp(name, "renderScale")) *value = pipeline.scale;
    else if (!strcmp(name, "enabled")) *value = pipeline.enabled;
    else if (!strcmp(name, "isActiveAndEnabled")) *value = 1;
    else if (!strcmp(name, "cullingMask")) *value = 0;
    else { assert(0); return 0; }
    return 1;
}
static void scalar(void* object, const char* name, float value) {
    assert(object == &pipeline && !strcmp(name, "renderScale"));
    if (!reject_pipeline_write) pipeline.scale = value;
}
static void set(void* object, const char* name, void* value) {
    assert(object == world && !strcmp(name, "targetTexture")); native_target = value;
}
static void boolean(void* object, const char* name, int value) {
    assert(object == composite && !strcmp(name, "enabled")); pipeline.enabled = value;
}
static int list_count(void* list) { assert(list == world_list); return 1; }
static void* item(void* list, int index) { assert(list == world_list && index == 0); return world; }

#include "../src/runtime/graphics/world_scale.h"

static void reset(void) {
    assert(!atomic_scale_active && !native_scaled_world_active);
    first = (struct Resolution){.percent = 53, .alive = 1, .camera = &main_camera};
    second = (struct Resolution){.percent = 77, .alive = 1, .camera = &main_camera};
    resolutions.count = 1; resolutions.items[0] = &first; resolutions.items[1] = &second;
    pipeline.scale = 0.6f; pipeline.enabled = 1;
    field_offset = 0x68; retained = reject_pipeline_write = failures = 0;
    world = &main_camera; target = &field; composite = &pipeline; world_list = &resolutions;
    native_target = target; modified = overlay_count = world_prefix = 1;
}
int main(void) {
    reset();
    assert(native_scale() && first.percent == 100 && pipeline.scale == 1 && retained == 2);
    assert(!native_scale());
    scaled_world_option(1);
    assert(native_scaled_world_active && first.percent == 53 && pipeline.scale == 0.6f);
    assert(!native_target && !pipeline.enabled);
    scaled_world_restore();
    assert(!native_scaled_world_active && first.percent == 100 && pipeline.scale == 1);
    assert(native_target == target && pipeline.enabled);
    restore_atomic_scale();
    assert(first.percent == 53 && pipeline.scale == 0.6f && !native_resolution);

    reset(); assert(native_scale()); scaled_world_option(1);
    first.percent = 80; pipeline.scale = 0.8f;
    scaled_world_restore(); restore_atomic_scale();
    assert(first.percent == 80 && pipeline.scale == 0.8f);
    assert(native_scale()); scaled_world_option(1);
    assert(first.percent == 80 && pipeline.scale == 0.8f);
    first.percent = 95; pipeline.scale = 0.95f;
    preserve_world_scale();
    scaled_world_restore(); scaled_world_option(1);
    assert(first.percent == 95 && pipeline.scale == 0.95f);
    scaled_world_restore(); restore_atomic_scale();
    assert(first.percent == 95 && pipeline.scale == 0.95f);

    reset(); resolutions.count = 2;
    assert(!native_scale() && first.percent == 53 && second.percent == 77 && !retained);
    reset(); field_offset = 0x6c;
    assert(!native_scale() && first.percent == 53 && !retained);
    reset(); first.percent = NAN;
    assert(!native_scale() && isnan(first.percent) && pipeline.scale == 0.6f && !retained);
    reset(); reject_pipeline_write = 1;
    assert(!native_scale() && atomic_scale_active);
    reject_pipeline_write = 0; restore_atomic_scale();
    assert(first.percent == 53 && pipeline.scale == 0.6f);

    reset(); assert(native_scale()); scaled_world_option(1); first.alive = 0;
    scaled_world_restore(); restore_atomic_scale();
    assert(!atomic_scale_active && !native_scaled_world_active && !native_resolution);
    puts("render scale: apply, world/UI split, restoration and rejection checks passed");
    return 0;
}
