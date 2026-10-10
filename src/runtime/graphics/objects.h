#pragma once
#include <time.h>
static void* klass(const char* space, const char* name, const char* assembly_name) {
    void* module = graphics_module("libil2cpp.so");
    API(void*, domain_get, (void));
    API(void*, domain_assembly_open, (void*, const char*));
    API(void*, assembly_get_image, (void*));
    API(void*, class_from_name, (void*, const char*, const char*));
    void* assembly = domain_assembly_open(domain_get(), assembly_name);
    return assembly ? class_from_name(assembly_get_image(assembly), space, name) : NULL;
}
static void* find_class(const char*);
static void log_asset_name(void*, void*);
static int failures;
static void* call(void* object, void* type, const char* name, int n, void** args) {
    void* module = graphics_module("libil2cpp.so");
    API(void*, class_get_method_from_name, (void*, const char*, int));
    API(void*, runtime_invoke, (void*, void*, void**, void**));
    API(void*, object_get_class, (void*));
    void *m = class_get_method_from_name(type ? type : object_get_class(object), name, n), *e = NULL;
    if (!m) {
        failures++;
        fprintf(stderr, "OPTIONS absent %s\n", name);
        return NULL;
    }
    void* v = runtime_invoke(m, object, args, &e);
    if (e) {
        failures++;
        fprintf(stderr, "OPTIONS exception %s %p\n", name, e);
        return NULL;
    }
    return v;
}
static int number(void* object, const char* property, char type, double* out) {
    void* module = graphics_module("libil2cpp.so");
    API(void*, object_unbox, (void*));
    char name[120];
    snprintf(name, sizeof(name), "get_%s", property);
    void* v = call(object, NULL, name, 0, NULL);
    if (!v)
        return 0;
    v = object_unbox(v);
    *out = type == 'f' ? *(float*)v : type == 'b' ? *(unsigned char*)v : *(int*)v;
    return 1;
}
static void property(void* object, const char* name, char type) {
    double n;
    if (number(object, name, type, &n))
        fprintf(stderr, "OPTIONS %s=%g\n", name, n);
}
static void* component(void* go, void* type) {
    void* module = graphics_module("libil2cpp.so");
    API(void*, class_get_type, (void*));
    API(void*, type_get_object, (void*));
    void* args[] = {type_get_object(class_get_type(type))};
    return call(go, NULL, "AddComponent", 1, args);
}
static void set(void* o, const char* property, void* value) {
    char name[100];
    snprintf(name, sizeof(name), "set_%s", property);
    void* args[] = {value};
    call(o, NULL, name, 1, args);
}
static void integer(void* o, const char* name, int value) { set(o, name, &value); }
static void scalar(void* o, const char* name, float value) { set(o, name, &value); }
static void boolean(void* o, const char* name, int value) {
    unsigned char v = value;
    set(o, name, &v);
}
static void* new_object(void* type) {
    void* module = graphics_module("libil2cpp.so");
    API(void*, object_new, (void*));
    return type ? object_new(type) : NULL;
}
static void* new_go(const char* name) {
    void* module = graphics_module("libil2cpp.so");
    API(void*, string_new, (const char*));
    void *go = new_object(find_class("GameObject")), *args[] = {string_new(name)};
    if (go)
        call(go, NULL, ".ctor", 1, args);
    return go;
}
static int identity(void* o) {
    void* module = graphics_module("libil2cpp.so");
    API(void*, object_unbox, (void*));
    void* v = o ? call(o, NULL, "GetInstanceID", 0, NULL) : NULL;
    return v ? *(int*)object_unbox(v) : 0;
}
static void *camera_class, *data_class, *object_class;
static struct {
    void* object;
    uintptr_t handle;
} composite_roots[192];
static unsigned composite_root_count;
static void retain_composite(void* o) {
    if (!o)
        return;
    for (unsigned i = 0; i < composite_root_count; i++)
        if (composite_roots[i].object == o)
            return;
    if (composite_root_count == 192)
        _exit(91);
    void* module = graphics_module("libil2cpp.so");
    API(uintptr_t, gchandle_new, (void*, unsigned char));
    uintptr_t h = gchandle_new(o, 0);
    if (!h)
        _exit(91);
    composite_roots[composite_root_count].object = o;
    composite_roots[composite_root_count++].handle = h;
}
static void release_composite_roots(void) {
    void* module = graphics_module("libil2cpp.so");
    API(void, gchandle_free, (uintptr_t));
    for (unsigned i = 0; i < composite_root_count; i++)
        gchandle_free(composite_roots[i].handle);
    fprintf(stderr, "COMPOSITE roots released=%u\n", composite_root_count);
    composite_root_count = 0;
}
static int alive(void* o) {
    if (!o)
        return 0;
    void* module = graphics_module("libil2cpp.so");
    API(void*, class_get_method_from_name, (void*, const char*, int));
    static unsigned char (*check)(void*, void*);
    if (!check) {
        void* m = class_get_method_from_name(find_class("Object"), "op_Implicit", 1);
        if (!m)
            _exit(91);
        check = *(void**)m;
    }
    return check(o, NULL) != 0;
}
static void install_composite_render_hook(void);
static int composite_list_size_offset, composite_list_array_offset;
static int output_width = 640, output_height = 480;
static void *view_camera, *world, *world_data, *world_list, *target, *root_go, *canvas_go, *image_go, *composite,
    *composite_list;
static void* stack[32];
static int stack_ids[32], stack_count, world_id, world_mask, modified;
static float world_rect[4];
static int world_prefix;
static int list_count(void* list) {
    double n = 0;
    if (!list || !number(list, "Count", 'i', &n) || n < 0 || n > 32)
        return -1;
    return (int)n;
}
static void* item(void* list, int i) {
    void* args[] = {&i};
    return call(list, NULL, "get_Item", 1, args);
}
static void add(void* list, void* o) {
    void* args[] = {o};
    call(list, NULL, "Add", 1, args);
}
static void destroy(void* o) {
    if (o) {
        void* args[] = {o};
        call(NULL, object_class, "Destroy", 1, args);
    }
}
static void restore(void) {
    if (alive(composite))
        boolean(composite, "enabled", 0);
    if (composite_list)
        call(composite_list, NULL, "Clear", 0, NULL);
    if (modified && alive(world)) {
        if (call(world, NULL, "get_targetTexture", 0, NULL) == target)
            set(world, "targetTexture", NULL);
        double mask = 0;
        if (number(world, "cullingMask", 'i', &mask) && (int)(int64_t)mask == (world_mask & ~(1 << 3)))
            integer(world, "cullingMask", world_mask);
    }
    if (alive(image_go))
        destroy(image_go);
    if (alive(canvas_go))
        destroy(canvas_go);
    if (alive(root_go))
        destroy(root_go);
    if (alive(target)) {
        call(target, NULL, "Release", 0, NULL);
        destroy(target);
    }
    fprintf(stderr, "COMPOSITE restored failures=%d time=%ld\n", failures, time(NULL));
    view_camera = NULL;
    world = NULL;
    world_data = NULL;
    world_list = NULL;
    target = NULL;
    root_go = NULL;
    canvas_go = NULL;
    image_go = NULL;
    composite = NULL;
    composite_list = NULL;
    modified = 0;
    stack_count = 0;
    world_prefix = 0;
}

static void* find_class(const char* name) {
    static struct {
        const char *name, *space, *assembly;
        void* type;
    } classes[] = {
        {"Camera", "UnityEngine", "UnityEngine.CoreModule", NULL},
        {"GameObject", "UnityEngine", "UnityEngine.CoreModule", NULL},
        {"Object", "UnityEngine", "UnityEngine.CoreModule", NULL},
        {"Canvas", "UnityEngine", "UnityEngine.UIModule", NULL},
        {"GraphicsSettings", "UnityEngine.Rendering", "UnityEngine.CoreModule", NULL},
        {"UniversalAdditionalCameraData", "UnityEngine.Rendering.Universal", "Unity.RenderPipelines.Universal.Runtime",
         NULL},
        {"TextMeshProUGUI", "TMPro", "Unity.TextMeshPro", NULL},
    };
    for (size_t i = 0; i < sizeof(classes) / sizeof(*classes); ++i)
        if (!strcmp(classes[i].name, name)) {
            if (!classes[i].type)
                classes[i].type = klass(classes[i].space, name, classes[i].assembly);
            return classes[i].type;
        }
    return NULL;
}

static void log_asset_name(void* module, void* obj) {
    API(void*, object_get_class, (void*));
    API(void*, class_get_method_from_name, (void*, const char*, int));
    API(void*, runtime_invoke, (void*, void*, void**, void**));
    void *m = class_get_method_from_name(object_get_class(obj), "get_name", 0), *exception = NULL;
    void* name = m ? runtime_invoke(m, obj, NULL, &exception) : NULL;
    if (name && !exception) {
        int n = *(int*)((char*)name + 16);
        uint16_t* chars = (void*)((char*)name + 20);
        for (int i = 0; i < n && i < 150; i++)
            fputc(chars[i] > 31 && chars[i] < 127 ? chars[i] : '?', stderr);
    }
    fputc('\n', stderr);
}

static int texture(void) {
    void *type = klass("UnityEngine", "RenderTexture", "UnityEngine.CoreModule"),
         *module = graphics_module("libil2cpp.so");
    if (!type)
        return 0;
    API(void*, class_get_methods, (void*, void**));
    API(const char*, method_get_name, (void*));
    API(unsigned, method_get_param_count, (void*));
    API(void*, method_get_param, (void*, unsigned));
    API(void*, class_from_type, (void*));
    API(const char*, class_get_name, (void*));
    API(void*, runtime_invoke, (void*, void*, void**, void**));
    void *ctor = NULL, *iter = NULL, *m;
    while ((m = class_get_methods(type, &iter))) {
        if (strcmp(method_get_name(m), ".ctor") || method_get_param_count(m) != 4)
            continue;
        void* last = class_from_type(method_get_param(m, 3));
        if (last && !strcmp(class_get_name(last), "RenderTextureFormat")) {
            ctor = m;
            break;
        }
    }
    if (!ctor) {
        fprintf(stderr, "COMPOSITE missing RenderTexture constructor\n");
        return 0;
    }
    target = new_object(type);
    if (!target)
        return 0;
    retain_composite(target);
    int width = output_width / 2, height = output_height / 2, depth = 24, format = 0;
    void *args[] = {&width, &height, &depth, &format}, *e = NULL;
    runtime_invoke(ctor, target, args, &e);
    if (e)
        return 0;
    integer(target, "antiAliasing", 1);
    integer(target, "filterMode", 0);
    boolean(target, "useMipMap", 0);
    boolean(target, "autoGenerateMips", 0);
    call(target, NULL, "Create", 0, NULL);
    property(target, "width", 'i');
    property(target, "height", 'i');
    property(target, "sRGB", 'b');
    return !failures;
}

static void* find_world_base(void* main) {
    if (!main)
        return NULL;
    void* module = graphics_module("libil2cpp.so");
    API(void*, class_get_type, (void*));
    API(void*, type_get_object, (void*));
    void* args[] = {type_get_object(class_get_type(data_class))};
    void* data = call(main, NULL, "GetComponent", 1, args);
    double kind = 0;
    if (data && number(data, "renderType", 'i', &kind) && kind == 0)
        return main;
    unsigned char no = 0;
    void* find_args[] = {args[0], &no};
    void* array = call(NULL, object_class, "FindObjectsOfType", 2, find_args);
    if (!array)
        return NULL;
    size_t n = *(size_t*)((char*)array + 24);
    if (n > 128)
        return NULL;
    void* result = NULL;
    for (size_t i = 0; i < n; i++) {
        void* d = ((void**)((char*)array + 32))[i];
        double mode = 0;
        if (!number(d, "renderType", 'i', &mode) || mode != 0)
            continue;
        void* list = call(d, NULL, "get_cameraStack", 0, NULL);
        int count = list_count(list);
        for (int j = 0; j < count; j++)
            if (item(list, j) == main) {
                if (result)
                    return NULL;
                result = call(d, NULL, "get_camera", 0, NULL);
            }
    }
    return result;
}

static int is_phone_native_camera(void* camera) {

    void* module = graphics_module("libil2cpp.so");
    API(void*, class_get_field_from_name, (void*, const char*));
    API(void, field_get_value, (void*, void*, void*));
    API(void*, object_get_class, (void*));
    void* type = klass("", "DavePhoneConroller", "Assembly-CSharp");
    if (!type)
        return 0;
    void* phone = call(NULL, type, "get_Current", 0, NULL);
    if (!alive(phone))
        return 0;
    void* field = class_get_field_from_name(object_get_class(phone), "m_PhoneCamera");
    if (!field)
        return 0;
    void* owned = NULL;
    field_get_value(phone, field, &owned);
    if (owned != camera)
        return 0;
    double mask = 0;
    if (!number(camera, "cullingMask", 'i', &mask) || mask != 65568 || call(camera, NULL, "get_targetTexture", 0, NULL))
        return 0;
    fprintf(stderr, "PHONE NATIVE camera=%d mask=65568 original_owned=1\n", identity(camera));
    return 1;
}

static void separate(void) {
    if (world)
        return;
    void* module = graphics_module("libil2cpp.so");
    API(void*, class_get_type, (void*));
    API(void*, type_get_object, (void*));
    API(void*, object_unbox, (void*));
    void *main = call(NULL, camera_class, "get_main", 0, NULL), *candidate = find_world_base(main);
    if (!candidate)
        return;
    void *args[] = {type_get_object(class_get_type(data_class))},
         *data = call(candidate, NULL, "GetComponent", 1, args);
    double mode, depth, mask;
    if (!data || !number(data, "renderType", 'i', &mode) || mode != 0 || !number(candidate, "depth", 'f', &depth) ||
        !number(candidate, "cullingMask", 'i', &mask))
        return;
    if (call(candidate, NULL, "get_targetTexture", 0, NULL)) {
        fprintf(stderr, "COMPOSITE existing target\n");
        return;
    }
    void* list = call(data, NULL, "get_cameraStack", 0, NULL);
    int count = list_count(list);
    if (count < 1 || count > 32)
        return;
    int prefix = 0, seen_ui = 0;
    for (int i = 0; i < count; i++) {
        void* c = item(list, i);
        double cm;
        if (!c || !number(c, "cullingMask", 'i', &cm))
            return;
        uint32_t bits = (uint32_t)(int64_t)cm;
        int ui = !(bits & ~((1u << 5) | (1u << 9) | (1u << 25) | (1u << 30))) ||
                 (bits == 65568 && is_phone_native_camera(c));
        if (ui)
            seen_ui = 1;
        else {
            if (seen_ui) {
                fprintf(stderr, "COMPOSITE interleaved world/UI stack\n");
                return;
            }
            prefix++;
        }
        stack[i] = c;
        stack_ids[i] = identity(c);
    }
    if (prefix == count)
        return;
    void* rect = call(candidate, NULL, "get_rect", 0, NULL);
    if (!rect)
        return;
    memcpy(world_rect, object_unbox(rect), sizeof(world_rect));
    if (world_rect[0] != 0 || world_rect[1] != 0 || world_rect[2] != 1 || world_rect[3] != 1) {
        fprintf(stderr, "COMPOSITE viewport unsupported\n");
        return;
    }
    void *gc = find_class("GraphicsSettings"), *asset = call(NULL, gc, "get_currentRenderPipeline", 0, NULL);
    double scale;
    if (!asset || !number(asset, "renderScale", 'f', &scale) || scale != 1) {
        fprintf(stderr, "COMPOSITE requires renderScale1\n");
        return;
    }
    world = candidate;
    view_camera = main;
    world_prefix = prefix;
    world_id = identity(world);
    world_mask = (int)(int64_t)mask;
    world_data = data;
    world_list = list;
    stack_count = count;
    retain_composite(view_camera);
    retain_composite(world);
    retain_composite(world_data);
    retain_composite(world_list);
    for (int i = 0; i < count; i++)
        retain_composite(stack[i]);
    API(void*, class_get_field_from_name, (void*, const char*));
    API(void*, object_get_class, (void*));
    API(int, field_get_offset, (void*));
    void *size_field = class_get_field_from_name(object_get_class(list), "_size"),
         *array_field = class_get_field_from_name(object_get_class(list), "_items");
    if (!size_field || !array_field)
        goto fail;
    composite_list_size_offset = field_get_offset(size_field);
    composite_list_array_offset = field_get_offset(array_field);
    if (composite_list_size_offset < 16 || composite_list_size_offset > 128 || composite_list_array_offset < 16 ||
        composite_list_array_offset > 128)
        goto fail;
    void* screen = klass("UnityEngine", "Screen", "UnityEngine.CoreModule");
    void *sw = call(NULL, screen, "get_width", 0, NULL), *sh = call(NULL, screen, "get_height", 0, NULL);
    if (!sw || !sh)
        goto fail;
    output_width = *(int*)object_unbox(sw);
    output_height = *(int*)object_unbox(sh);
    if (output_width < 320 || output_width > 1920 || output_height < 240 || output_height > 1080)
        goto fail;
    install_composite_render_hook();
    if (!texture())
        goto fail;
    root_go = new_go("PortWorldCompositeCamera");
    if (!root_go)
        goto fail;
    retain_composite(root_go);
    composite = component(root_go, camera_class);
    if (!composite)
        goto fail;
    retain_composite(composite);
    boolean(composite, "enabled", 0);
    integer(composite, "cullingMask", 1 << 3);
    scalar(composite, "depth", (float)depth + 1);
    integer(composite, "clearFlags", 2);
    float black[] = {0, 0, 0, 1};
    set(composite, "backgroundColor", black);
    boolean(composite, "orthographic", 1);
    scalar(composite, "orthographicSize", output_height / 2.f);
    scalar(composite, "nearClipPlane", 0.3f);
    scalar(composite, "farClipPlane", 10);
    boolean(composite, "allowHDR", 0);
    boolean(composite, "allowMSAA", 0);
    boolean(composite, "useOcclusionCulling", 0);
    void* cd = component(root_go, data_class);
    if (!cd)
        goto fail;
    integer(cd, "renderType", 0);
    boolean(cd, "renderShadows", 0);
    boolean(cd, "renderPostProcessing", 0);
    boolean(cd, "requiresDepthTexture", 0);
    boolean(cd, "requiresColorTexture", 0);
    composite_list = call(cd, NULL, "get_cameraStack", 0, NULL);
    if (list_count(composite_list) != 0)
        goto fail;
    retain_composite(composite_list);
    canvas_go = new_go("PortWorldCompositeCanvas");
    if (!canvas_go)
        goto fail;
    retain_composite(canvas_go);
    integer(canvas_go, "layer", 3);
    void* canvas = component(canvas_go, find_class("Canvas"));
    if (!canvas)
        goto fail;
    integer(canvas, "renderMode", 1);
    set(canvas, "worldCamera", composite);
    scalar(canvas, "planeDistance", 1);
    integer(canvas, "sortingOrder", -32768);
    image_go = new_go("PortWorldCompositeImage");
    if (!image_go)
        goto fail;
    retain_composite(image_go);
    integer(image_go, "layer", 3);
    void* raw = component(image_go, klass("UnityEngine.UI", "RawImage", "UnityEngine.UI"));
    if (!raw)
        goto fail;
    void *transform = call(image_go, NULL, "get_transform", 0, NULL),
         *parent = call(canvas_go, NULL, "get_transform", 0, NULL);
    unsigned char preserve = 0;
    void* pargs[] = {parent, &preserve};
    call(transform, NULL, "SetParent", 2, pargs);
    float zero[] = {0, 0}, one[] = {1, 1}, white[] = {1, 1, 1, 1};
    set(transform, "anchorMin", zero);
    set(transform, "anchorMax", one);
    set(transform, "offsetMin", zero);
    set(transform, "offsetMax", zero);
    set(raw, "texture", target);
    set(raw, "color", white);
    boolean(raw, "raycastTarget", 0);
    if (failures)
        goto fail;
    modified = 1;
    for (int i = world_prefix; i < count; i++)
        add(composite_list, stack[i]);
    integer(world, "cullingMask", world_mask & ~(1 << 3));
    set(world, "targetTexture", target);
    boolean(composite, "enabled", 1);
    fprintf(stderr,
            "COMPOSITE enabled world=%d cameras=%d world_prefix=%d world_target=%dx%d native_ui=%dx%d failures=%d "
            "time=%ld\n",
            world_id, count, world_prefix, output_width / 2, output_height / 2, output_width, output_height, failures,
            time(NULL));
    property(world, "pixelWidth", 'i');
    property(world, "pixelHeight", 'i');
    property(composite, "pixelWidth", 'i');
    property(composite, "pixelHeight", 'i');
    return;
fail:
    fprintf(stderr, "COMPOSITE setup failed count=%d\n", failures);
    restore();
}
