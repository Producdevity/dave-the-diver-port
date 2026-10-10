#pragma once
#include "../camera_options.h"
static DaveCameraOptionsState effect_state;
static int restore_camera_effects(void* context, const DaveCameraOptions* e) {
    (void)context;
    if (!alive(e->component))
        return 0;
    void* camera = call(e->component, NULL, "get_camera", 0, NULL);
    if (identity(camera) != e->camera_id)
        return 0;
    int previous_failures = failures;
    boolean(e->component, "renderPostProcessing", e->post_processing);
    boolean(e->component, "renderShadows", e->shadows);
    return previous_failures == failures;
}
static void effects_options(const char* action) {
    void* module = graphics_module("libil2cpp.so");
    API(void*, class_get_type, (void*));
    API(void*, type_get_object, (void*));
    if (!strcmp(action, "effects-restore")) {
        size_t count = effect_state.count;
        dave_camera_options_restore(&effect_state, NULL, restore_camera_effects);
        fprintf(stderr, "RENDER OPTIONS restored cameras=%zu failures=%d\n", count, failures);
        return;
    }
    void* data_type = find_class("UniversalAdditionalCameraData");
    unsigned char no = 0;
    void* args[] = {type_get_object(class_get_type(data_type)), &no};
    void* array = call(NULL, find_class("Object"), "FindObjectsOfType", 2, args);
    if (!array)
        return;
    size_t count = *(size_t*)((char*)array + 24);
    if (count > 64)
        return;
    for (size_t i = 0; i < count; i++) {
        void* data = ((void**)((char*)array + 32))[i];
        void* camera = call(data, NULL, "get_camera", 0, NULL);
        int id = identity(camera);
        size_t n = 0;
        for (; n < effect_state.count; n++)
            if (effect_state.cameras[n].camera_id == id)
                break;
        if (n == effect_state.count) {
            double post = 0, shadows = 0;
            if (!number(data, "renderPostProcessing", 'b', &post) || !number(data, "renderShadows", 'b', &shadows))
                return;
            int recorded =
                dave_camera_options_record(&effect_state, data, id, (unsigned char)post, (unsigned char)shadows);
            if (recorded < 0)
                return;
            if (recorded)
                retain_composite(data);
        }
        boolean(data, !strcmp(action, "effects-off") ? "renderPostProcessing" : "renderShadows", 0);
    }
    fprintf(stderr, "RENDER OPTIONS action=%s cameras=%zu failures=%d\n", action, count, failures);
}
struct FeatureState {
    uintptr_t handle;
    unsigned char active;
};
static struct FeatureState feature_states[128];
static unsigned feature_count;
static void renderer_features(const char* action) {
    void* module = graphics_module("libil2cpp.so");
    API(uintptr_t, gchandle_new, (void*, unsigned char));
    API(void*, gchandle_get_target, (uintptr_t));
    API(void, gchandle_free, (uintptr_t));
    API(void*, object_get_class, (void*));
    API(const char*, class_get_name, (void*));
    API(void*, class_get_field_from_name, (void*, const char*));
    API(void, field_get_value, (void*, void*, void*));
    if (!strcmp(action, "features-restore")) {
        unsigned restored = feature_count;
        for (unsigned i = 0; i < feature_count; i++) {
            void* feature = gchandle_get_target(feature_states[i].handle);
            void* args[] = {&feature_states[i].active};
            call(feature, NULL, "SetActive", 1, args);
            double active = -1;
            if (!number(feature, "isActive", 'b', &active) || active != feature_states[i].active)
                failures++;
            gchandle_free(feature_states[i].handle);
        }
        feature_count = 0;
        fprintf(stderr, "RENDER FEATURES restored=%u failures=%d\n", restored, failures);
        return;
    }
    const int ui_blur_only = 1;
    void* asset = call(NULL, find_class("GraphicsSettings"), "get_currentRenderPipeline", 0, NULL);
    if (!asset)
        return;
    void* field = class_get_field_from_name(object_get_class(asset), "m_RendererDataList");
    if (!field)
        return;
    void* array = NULL;
    field_get_value(asset, field, &array);
    if (!array)
        return;
    size_t n = *(size_t*)((char*)array + 24);
    if (n > 32)
        return;
    for (size_t i = 0; i < n; i++) {
        void* data = ((void**)((char*)array + 32))[i];
        if (!data)
            continue;
        void* features = call(data, NULL, "get_rendererFeatures", 0, NULL);
        int count = list_count(features);
        if (count < 0)
            return;
        for (int j = 0; j < count; j++) {
            void* feature = item(features, j);
            if (!feature)
                continue;
            const char* name = class_get_name(object_get_class(feature));
            double active = 0;
            if (!number(feature, "isActive", 'b', &active))
                return;
            fprintf(stderr, "RENDER FEATURE renderer=%zu active=%.0f type=%s\n", i, active, name);
            if (!strcmp(action, "features") || !active || !strcmp(name, "AndroidVulkanDepthFix"))
                continue;
            if (ui_blur_only && strcmp(name, "KawaseBlur"))
                continue;
            int retained = 0;
            for (unsigned k = 0; k < feature_count; k++)
                if (gchandle_get_target(feature_states[k].handle) == feature) {
                    retained = 1;
                    break;
                }
            if (retained)
                continue;
            if (feature_count == 128) {
                failures++;
                return;
            }
            uintptr_t handle = gchandle_new(feature, 0);
            if (!handle) {
                failures++;
                return;
            }
            feature_states[feature_count++] = (struct FeatureState){handle, (unsigned char)active};
            unsigned char disabled = 0;
            void* args[] = {&disabled};
            call(feature, NULL, "SetActive", 1, args);
            if (!number(feature, "isActive", 'b', &active) || active)
                failures++;
        }
    }
    fprintf(stderr, "RENDER FEATURES action=%s changed=%u failures=%d\n", action, feature_count, failures);
}
