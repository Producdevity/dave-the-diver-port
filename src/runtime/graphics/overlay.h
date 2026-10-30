#pragma once
static int canvas_pixels(void* canvas, void* camera, void* corners, float output[8]) {
    void* module = graphics_module("libil2cpp.so");
    API(void*, object_unbox, (void*));
    double active = 0;
    if (!number(canvas, "isActiveAndEnabled", 'b', &active))
        return 0;
    void* tr = call(canvas, NULL, "get_transform", 0, NULL);
    if (!tr)
        return 0;
    void* args[] = {corners};
    call(tr, NULL, "GetWorldCorners", 1, args);
    if (failures)
        return 0;
    float* values = (float*)((char*)corners + 32);
    double near = 0, far = 0;
    if (!number(camera, "nearClipPlane", 'f', &near) || !number(camera, "farClipPlane", 'f', &far))
        return 0;
    for (int i = 0; i < 4; i++) {
        void* point_args[] = {values + i * 3};
        void* point = call(camera, NULL, "WorldToScreenPoint", 1, point_args);
        if (!point)
            return 0;
        float* p = object_unbox(point);
        if (!isfinite(p[0]) || !isfinite(p[1]) || !isfinite(p[2]) || (active && (p[2] <= near || p[2] >= far)))
            return 0;
        output[i * 2] = p[0];
        output[i * 2 + 1] = p[1];
    }
    return 1;
}

#include <math.h>
static struct {
    void *canvas, *camera;
    int order, root, deferred;
    float points[8];
} overlay_canvases[128];
static unsigned overlay_count;
static int overlay_slots[32];
#include "overlay_references.h"
static void remesh_overlay_text(void) {
    void* module = graphics_module("libil2cpp.so");
    API(void*, class_get_type, (void*));
    API(void*, type_get_object, (void*));
    API(uintptr_t, gchandle_new, (void*, unsigned char));
    API(void, gchandle_free, (uintptr_t));
    void* tc = find_class("TextMeshProUGUI");
    if (!tc)
        return;
    unsigned char inactive = 0;
    void* args[] = {type_get_object(class_get_type(tc)), &inactive};
    void* all = call(NULL, find_class("Object"), "FindObjectsOfType", 2, args);
    if (!all)
        return;
    size_t n = *(size_t*)((char*)all + 24);
    if (n > 4096)
        return;
    uintptr_t held = gchandle_new(all, 0);
    if (!held)
        return;
    unsigned refreshed = 0;
    for (size_t i = 0; i < n; i++) {
        void *text = ((void**)((char*)all + 32))[i], *canvas = call(text, NULL, "get_canvas", 0, NULL);
        int owned = 0;
        for (unsigned j = 0; j < overlay_count; j++)
            if (canvas == overlay_canvases[j].canvas) {
                owned = 1;
                break;
            }
        if (!owned)
            continue;
        unsigned char no = 0, yes = 1;
        void* force[] = {&no, &yes};
        call(text, NULL, "ForceMeshUpdate", 2, force);
        refreshed++;
    }
    gchandle_free(held);
    fprintf(stderr, "UI OVERLAY text_refreshed=%u failures=%d\n", refreshed, failures);
}
static void restore_ui_overlay(void) {
    if (!overlay_count) {
        release_overlay();
        return;
    }
    overlay_mutating = 1;
    for (unsigned i = 0; i < overlay_count; i++)
        if (alive(overlay_canvases[i].canvas)) {
            void* c = overlay_canvases[i].canvas;
            if (overlay_canvases[i].deferred)
                continue;
            if (overlay_canvases[i].root) {
                integer(c, "renderMode", 1);
                if (alive(overlay_canvases[i].camera))
                    set(c, "worldCamera", overlay_canvases[i].camera);
            }
            integer(c, "sortingOrder", overlay_canvases[i].order);
        }
    if (alive(composite)) {
        call(composite_list, NULL, "Clear", 0, NULL);
        for (int i = world_prefix; i < stack_count; i++)
            if (alive(stack[i])) {
                if (overlay_slots[i])
                    boolean(stack[i], "enabled", 1);
                add(composite_list, stack[i]);
            }
    }
    overlay_count = 0;
    memset(overlay_slots, 0, sizeof overlay_slots);
    call(NULL, find_class("Canvas"), "ForceUpdateCanvases", 0, NULL);
    release_overlay();
    overlay_mutating = 0;
    fprintf(stderr, "UI OVERLAY restored failures=%d\n", failures);
}
static int overlay_pixels(void* canvas, void* corners, float points[8]) {
    void* module = graphics_module("libil2cpp.so");
    API(void*, object_unbox, (void*));
    void* tr = call(canvas, NULL, "get_transform", 0, NULL);
    if (!tr)
        return 0;
    void* args[] = {corners};
    call(tr, NULL, "GetWorldCorners", 1, args);
    if (failures)
        return 0;
    float* values = (float*)((char*)corners + 32);
    void* utility = klass("UnityEngine", "RectTransformUtility", "UnityEngine.UIModule");
    if (!utility)
        return 0;
    for (int i = 0; i < 4; i++) {
        void* point_args[] = {NULL, values + i * 3};
        void* value = call(NULL, utility, "WorldToScreenPoint", 2, point_args);
        if (!value)
            return 0;
        float* point = object_unbox(value);
        if (!isfinite(point[0]) || !isfinite(point[1]))
            return 0;
        points[i * 2] = point[0];
        points[i * 2 + 1] = point[1];
    }
    return 1;
}
static int overlay_renderers_owned(void) {
    void* module = graphics_module("libil2cpp.so");
    API(void*, class_get_type, (void*));
    API(void*, type_get_object, (void*));
    API(uintptr_t, gchandle_new, (void*, unsigned char));
    API(void, gchandle_free, (uintptr_t));
    void* type = klass("UnityEngine", "Renderer", "UnityEngine.CoreModule");
    if (!type)
        return 0;
    void* args[] = {type_get_object(class_get_type(type))};
    void* all = call(NULL, object_class, "FindObjectsOfType", 1, args);
    if (!all)
        return 0;
    size_t n = *(size_t*)((char*)all + 24);
    if (n > 65536)
        return 0;
    uintptr_t held = gchandle_new(all, 0);
    if (!held)
        return 0;
    int valid = 1;
    for (size_t i = 0; valid && i < n; i++) {
        void* r = ((void**)((char*)all + 32))[i];
        double enabled = 0, layer = 0;
        if (!number(r, "enabled", 'b', &enabled)) {
            valid = 0;
            break;
        }
        if (!enabled)
            continue;
        void* go = call(r, NULL, "get_gameObject", 0, NULL);
        if (!go || !number(go, "layer", 'i', &layer)) {
            valid = 0;
            break;
        }
        if (layer != 5 && layer != 9)
            continue;
        void* tr = call(go, NULL, "get_transform", 0, NULL);
        int owned = 0;
        for (int depth = 0; tr && depth < 64; depth++) {
            void* ca[] = {type_get_object(class_get_type(find_class("Canvas")))};
            void* c = call(tr, NULL, "GetComponent", 1, ca);
            if (c) {
                void* root = call(c, NULL, "get_rootCanvas", 0, NULL);
                for (unsigned j = 0; j < overlay_count; j++)
                    if (overlay_canvases[j].root && overlay_canvases[j].canvas == root)
                        owned = 1;
                break;
            }
            tr = call(tr, NULL, "get_parent", 0, NULL);
        }
        if (!owned) {
            fprintf(stderr, "UI OVERLAY unowned renderer layer=%.0f id=%d name=", layer, identity(r));
            log_asset_name(module, r);
            valid = 0;
        }
    }
    gchandle_free(held);
    return valid && !failures;
}
static int overlay_recorded(void* canvas) {
    for (unsigned i = 0; i < overlay_count; i++)
        if (overlay_canvases[i].canvas == canvas)
            return 1;
    return 0;
}
// Unity reports a disabled nested canvas as its own root, so its sorting order would miss the
// overlay offset and draw beneath its converted parent once enabled.
static void overlay_inactive_nested(void** canvases, size_t n, void* canvas_type, int layer_id) {
    for (size_t i = 0; i < n && overlay_count < 128; i++) {
        void* c = canvases[i];
        double active = 1, override = 0, order = 0, layer = 0;
        if (overlay_recorded(c) || !number(c, "isActiveAndEnabled", 'b', &active) || active ||
            !number(c, "overrideSorting", 'b', &override) || !override)
            continue;
        void *top = NULL, *tr = call(c, NULL, "get_transform", 0, NULL);
        tr = tr ? call(tr, NULL, "get_parent", 0, NULL) : NULL;
        for (int depth = 0; tr && depth < 64; depth++) {
            void* args[] = {canvas_type};
            void* found = call(tr, NULL, "GetComponent", 1, args);
            if (found)
                top = found;
            tr = call(tr, NULL, "get_parent", 0, NULL);
        }
        unsigned owner = 0;
        while (owner < overlay_count && (overlay_canvases[owner].canvas != top || !overlay_canvases[owner].root ||
                                         overlay_canvases[owner].deferred))
            owner++;
        if (owner == overlay_count || !number(c, "sortingOrder", 'i', &order) || fabs(order) > 512 ||
            !number(c, "sortingLayerID", 'i', &layer) || (int)layer != layer_id)
            continue;
        unsigned at = overlay_count++;
        overlay_canvases[at].canvas = c;
        overlay_canvases[at].camera = overlay_canvases[owner].camera;
        overlay_canvases[at].order = (int)order;
        overlay_canvases[at].root = 0;
        overlay_canvases[at].deferred = 0;
    }
}
static void overlay_ui_cameras(void) {
    if (!world || !composite_list || overlay_count)
        return;
    uint64_t revision = overlay_revision;
    void* module = graphics_module("libil2cpp.so");
    API(void*, class_get_type, (void*));
    API(void*, type_get_object, (void*));
    API(void*, array_new, (void*, uintptr_t));
    API(uintptr_t, gchandle_new, (void*, unsigned char));
    API(void, gchandle_free, (uintptr_t));
    unsigned char yes = 1;
    void* args[] = {type_get_object(class_get_type(find_class("Canvas"))), &yes};
    void* array = call(NULL, object_class, "FindObjectsOfType", 2, args);
    if (!array)
        return;
    size_t n = *(size_t*)((char*)array + 24);
    if (n > 2048)
        return;
    uintptr_t held = gchandle_new(array, 0);
    if (!held)
        return;
    void* corners = array_new(klass("UnityEngine", "Vector3", "UnityEngine.CoreModule"), 4);
    if (!corners) {
        gchandle_free(held);
        return;
    }
    uintptr_t ch = gchandle_new(corners, 0);
    if (!ch) {
        gchandle_free(held);
        return;
    }
    memset(overlay_slots, 0, sizeof overlay_slots);
    int layer_id = 0, have_layer = 0, valid = 1, roots = 0;
    call(NULL, find_class("Canvas"), "ForceUpdateCanvases", 0, NULL);
    for (size_t i = 0; valid && i < n; i++) {
        void *c = ((void**)((char*)array + 32))[i], *root = call(c, NULL, "get_rootCanvas", 0, NULL);
        double is_root = 0, mode = 0, order = 0, layer = 0;
        if (!root || !number(root, "renderMode", 'i', &mode) || mode != 1)
            continue;
        double active = 1;
        if (!number(root, "isActiveAndEnabled", 'b', &active)) {
            valid = 0;
            break;
        }
        void* cam = call(root, NULL, "get_worldCamera", 0, NULL);
        for (int j = 0; j < stack_count; j++) {
            double mask = 0;
            if (cam != stack[j] || !number(cam, "cullingMask", 'i', &mask) || (mask != 32 && mask != 544))
                continue;
            if (overlay_count == 128 || !number(c, "sortingOrder", 'i', &order) || fabs(order) > 512 ||
                !number(c, "isRootCanvas", 'b', &is_root) || !number(c, "sortingLayerID", 'i', &layer) ||
                (have_layer && layer != layer_id)) {
                valid = 0;
                break;
            }
            have_layer = 1;
            layer_id = (int)layer;
            unsigned at = overlay_count++;
            overlay_canvases[at].canvas = c;
            overlay_canvases[at].camera = cam;
            overlay_canvases[at].order = (int)order;
            overlay_canvases[at].root = (int)is_root;
            overlay_canvases[at].deferred = !active;
            if (is_root) {
                roots++;
                overlay_slots[j] = 1;
                if (active && !canvas_pixels(c, cam, corners, overlay_canvases[at].points))
                    valid = 0;
            }
            break;
        }
    }
    if (roots && valid && !failures)
        overlay_inactive_nested((void**)((char*)array + 32), n, args[0], layer_id);
    if (!roots || failures || !valid || !overlay_renderers_owned()) {
        fprintf(stderr, "UI OVERLAY rejected before mutation roots=%d canvases=%u failures=%d\n", roots, overlay_count,
                failures);
        overlay_count = 0;
        memset(overlay_slots, 0, sizeof overlay_slots);
        gchandle_free(ch);
        gchandle_free(held);
        return;
    }
    overlay_mutating = 1;
    for (unsigned i = 0; i < overlay_count; i++) {
        void* c = overlay_canvases[i].canvas;
        retain_overlay(c);
        if (overlay_canvases[i].deferred)
            continue;
        int index = 0;
        while (index < stack_count && stack[index] != overlay_canvases[i].camera)
            index++;
        if (overlay_canvases[i].root)
            integer(c, "renderMode", 0);
        integer(c, "sortingOrder", index * 2048 + overlay_canvases[i].order);
    }
    call(NULL, find_class("Canvas"), "ForceUpdateCanvases", 0, NULL);
    remesh_overlay_text();
    float error = 0;
    for (unsigned i = 0; i < overlay_count; i++)
        if (overlay_canvases[i].root && !overlay_canvases[i].deferred) {
            float after[8];
            if (!overlay_pixels(overlay_canvases[i].canvas, corners, after)) {
                valid = 0;
                break;
            }
            float root_error = 0;
            for (int j = 0; j < 8; j++)
                root_error = fmaxf(root_error, fabsf(after[j] - overlay_canvases[i].points[j]));
            error = fmaxf(error, root_error);
            double active = 0;
            number(overlay_canvases[i].canvas, "isActiveAndEnabled", 'b', &active);
            fprintf(stderr, "UI OVERLAY root id=%d active=%.0f error=%.6f before=%.3f,%.3f after=%.3f,%.3f name=",
                    identity(overlay_canvases[i].canvas), active, root_error, overlay_canvases[i].points[0],
                    overlay_canvases[i].points[1], after[0], after[1]);
            log_asset_name(module, overlay_canvases[i].canvas);
        }
    if (error > .25f || failures)
        valid = 0;
    fprintf(stderr, "UI OVERLAY geometry roots=%d canvases=%u maximum_error=%.6f accepted=%d\n", roots, overlay_count,
            error, valid);
    if (!valid) {
        restore_ui_overlay();
        gchandle_free(ch);
        gchandle_free(held);
        return;
    }
    call(composite_list, NULL, "Clear", 0, NULL);
    int removed = 0;
    for (int i = world_prefix; i < stack_count; i++)
        if (overlay_slots[i]) {
            boolean(stack[i], "enabled", 0);
            removed++;
        } else
            add(composite_list, stack[i]);
    fprintf(stderr, "UI OVERLAY cameras_removed=%d canvases=%u world_prefix_excluded=%d failures=%d\n", removed,
            overlay_count, world_prefix, failures);
    overlay_mutating = 0;
    overlay_applied_revision = revision;
    gchandle_free(ch);
    gchandle_free(held);
}
