#pragma once
static int composite_renderer_index = -1;
static void composite_ui_renderer(void) {
    if (!world || !composite || stack_count < 1)
        return;
    void* module = graphics_module("libil2cpp.so");
    API(void*, class_get_field_from_name, (void*, const char*));
    API(void, field_get_value, (void*, void*, void*));
    API(void*, class_get_type, (void*));
    API(void*, type_get_object, (void*));
    void* field = class_get_field_from_name(data_class, "m_RendererIndex");
    if (!field)
        return;
    void* type = type_get_object(class_get_type(data_class));
    void* args[] = {type};
    int selected = -1;
    for (int i = 0; i < stack_count; i++) {
        double mask = 0;
        if (!number(stack[i], "cullingMask", 'i', &mask) || mask != 32)
            continue;
        void* data = call(stack[i], NULL, "GetComponent", 1, args);
        if (!data)
            return;
        int index = -1;
        field_get_value(data, field, &index);
        if (index < 0 || (selected >= 0 && selected != index))
            return;
        selected = index;
    }
    if (selected < 0)
        return;
    composite_renderer_index = selected;
    void* data = call(composite, NULL, "GetComponent", 1, args);
    if (!data)
        return;
    int previous = -1;
    field_get_value(data, field, &previous);
    void* index_args[] = {&selected};
    call(data, NULL, "SetRenderer", 1, index_args);
    int result = -1;
    field_get_value(data, field, &result);
    fprintf(stderr, "COMPOSITE UI renderer previous=%d requested=%d actual=%d failures=%d\n", previous, selected,
            result, failures);
}

static void* ui_target_data;
static int ui_target_mode;
static void ui_target_option(int restore_mode) {
    if (restore_mode) {
        if (ui_target_data && alive(ui_target_data)) {
            integer(ui_target_data, "intermediateTextureMode", ui_target_mode);
            fprintf(stderr, "UI TARGET restored mode=%d failures=%d\n", ui_target_mode, failures);
        }
        ui_target_data = NULL;
        return;
    }
    if (ui_target_data || !world || !composite)
        return;
    composite_ui_renderer();
    if (composite_renderer_index < 0)
        return;
    void* module = graphics_module("libil2cpp.so");
    API(void*, class_get_field_from_name, (void*, const char*));
    API(void*, object_get_class, (void*));
    API(void, field_get_value, (void*, void*, void*));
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
    if (n > 64 || (size_t)composite_renderer_index >= n)
        return;
    void* data = ((void**)((char*)array + 32))[composite_renderer_index];
    double before;
    if (!data || !number(data, "intermediateTextureMode", 'i', &before) || before != 1)
        return;
    ui_target_data = data;
    retain_composite(data);
    ui_target_mode = (int)before;
    integer(data, "intermediateTextureMode", 0);
    double after = -1;
    number(data, "intermediateTextureMode", 'i', &after);
    fprintf(stderr, "UI TARGET renderer=%d before=%d after=%.0f failures=%d\n", composite_renderer_index,
            ui_target_mode, after, failures);
}
