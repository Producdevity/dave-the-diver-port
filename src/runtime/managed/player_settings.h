#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>

using ManagedLookup = void* (*)(const char*);
using ManagedResolve = const void* (*)(const char*);
using ManagedRegister = void (*)(const char*, const void*);
extern "C" bool unity_configure_uploads(ManagedResolve, ManagedRegister);

template<class T> static T managedFunction(ManagedLookup lookup, const char* name) {
    auto function = reinterpret_cast<T>(lookup(name));
    if (!function) { std::fprintf(stderr, "Missing IL2CPP API %s\n", name); _exit(91); }
    return function;
}
static uintptr_t layout_cache_handle;
static void* layout_cache_dispose;
static void configureInputLayoutCache(ManagedLookup lookup, bool acquire) {
    auto invoke = managedFunction<void* (*)(void*, void*, void**, void**)>(lookup, "il2cpp_runtime_invoke");
    auto unbox = managedFunction<void* (*)(void*)>(lookup, "il2cpp_object_unbox");
    auto get_target = managedFunction<void* (*)(uintptr_t)>(lookup, "il2cpp_gchandle_get_target");
    auto free_handle = managedFunction<void (*)(uintptr_t)>(lookup, "il2cpp_gchandle_free");
    void* exception = nullptr;
    if (!acquire) {
        if (!layout_cache_handle) return;
        auto value = get_target(layout_cache_handle);
        if (!value) _exit(91);
        invoke(layout_cache_dispose, unbox(value), nullptr, &exception);
        free_handle(layout_cache_handle);
        layout_cache_handle = 0;
        if (exception) _exit(91);
        std::fprintf(stderr, "Input layout startup cache released\n");
        return;
    }
    if (layout_cache_handle) return;
    auto domain = managedFunction<void* (*)()>(lookup, "il2cpp_domain_get")();
    auto open = managedFunction<void* (*)(void*, const char*)>(lookup, "il2cpp_domain_assembly_open");
    auto image = managedFunction<void* (*)(void*)>(lookup, "il2cpp_assembly_get_image");
    auto find = managedFunction<void* (*)(void*, const char*, const char*)>(lookup, "il2cpp_class_from_name");
    auto method = managedFunction<void* (*)(void*, const char*, int)>(lookup, "il2cpp_class_get_method_from_name");
    auto nested = managedFunction<void* (*)(void*, void**)>(lookup, "il2cpp_class_get_nested_types");
    auto name = managedFunction<const char* (*)(void*)>(lookup, "il2cpp_class_get_name");
    auto retain = managedFunction<uintptr_t (*)(void*, unsigned char)>(lookup, "il2cpp_gchandle_new");
    auto assembly = open(domain, "Unity.InputSystem");
    auto klass = assembly ? find(image(assembly), "UnityEngine.InputSystem.Layouts", "InputControlLayout") : nullptr;
    auto cache = klass ? method(klass, "CacheRef", 0) : nullptr;
    void* iterator = nullptr;
    void* child = nullptr;
    while (klass && (child = nested(klass, &iterator)))
        if (!std::strcmp(name(child), "CacheRefInstance")) layout_cache_dispose = method(child, "Dispose", 0);
    if (!cache || !layout_cache_dispose) _exit(91);
    auto value = invoke(cache, nullptr, nullptr, &exception);
    if (!value || exception) _exit(91);
    layout_cache_handle = retain(value, 0);
    if (!layout_cache_handle) {
        invoke(layout_cache_dispose, unbox(value), nullptr, &exception);
        _exit(91);
    }
    std::fprintf(stderr, "Input layout startup cache acquired\n");
}
static void (*screen_resolution)(int, int, int, void*);
static int screen_width, screen_height;
static void limitScreenResolution(int width, int height, int mode, void* refresh) {
    int applied_width = std::min(width, screen_width);
    int applied_height = std::min(height, screen_height);
    std::fprintf(stderr, "Screen resolution requested=%dx%d applied=%dx%d\n", width, height, applied_width, applied_height);
    screen_resolution(applied_width, applied_height, mode, refresh);
}
static void configureShaderCache(ManagedLookup lookup) {
    auto domain = managedFunction<void* (*)()>(lookup, "il2cpp_domain_get")();
    auto open = managedFunction<void* (*)(void*, const char*)>(lookup, "il2cpp_domain_assembly_open");
    auto image = managedFunction<void* (*)(void*)>(lookup, "il2cpp_assembly_get_image");
    auto find = managedFunction<void* (*)(void*, const char*, const char*)>(lookup, "il2cpp_class_from_name");
    auto method = managedFunction<void* (*)(void*, const char*, int)>(lookup, "il2cpp_class_get_method_from_name");
    auto invoke = managedFunction<void* (*)(void*, void*, void**, void**)>(lookup, "il2cpp_runtime_invoke");
    auto unbox = managedFunction<void* (*)(void*)>(lookup, "il2cpp_object_unbox");
    auto assembly = open(domain, "UnityEngine.CoreModule");
    auto klass = assembly ? find(image(assembly), "UnityEngine", "Shader") : nullptr;
    auto getter = klass ? method(klass, "get_maximumChunksOverride", 0) : nullptr;
    auto setter = klass ? method(klass, "set_maximumChunksOverride", 1) : nullptr;
    if (!getter || !setter) _exit(91);
    void* exception = nullptr;
    auto value = invoke(getter, nullptr, nullptr, &exception);
    if (!value || exception) _exit(91);
    int before = *static_cast<int*>(unbox(value));
    int chunks = 1;
    void* arguments[] = {&chunks};
    invoke(setter, nullptr, arguments, &exception);
    if (exception) _exit(91);
    value = invoke(getter, nullptr, nullptr, &exception);
    if (!value || exception || *static_cast<int*>(unbox(value)) != chunks) _exit(91);
    std::fprintf(stderr, "Shader chunks after initialization: before=%d applied=%d\n", before, chunks);
}
static void configureManagedSettings(ManagedLookup lookup, const std::string& asset_path) {
    if (!lookup) _exit(91);
    configureInputLayoutCache(lookup, true);
    configureShaderCache(lookup);
    auto resolve = managedFunction<ManagedResolve>(lookup, "il2cpp_resolve_icall");
    auto bind = managedFunction<ManagedRegister>(lookup, "il2cpp_add_internal_call");
    const char* resolution = "UnityEngine.Screen::SetResolution_Injected(System.Int32,System.Int32,UnityEngine.FullScreenMode,UnityEngine.RefreshRate&)";
    screen_resolution = reinterpret_cast<decltype(screen_resolution)>(const_cast<void*>(resolve(resolution)));
    dave_graphics_size(&screen_width, &screen_height);
    if (!screen_resolution || screen_width <= 0 || screen_height <= 0) _exit(91);
    bind(resolution, reinterpret_cast<const void*>(&limitScreenResolution));
    if (!unity_configure_uploads(resolve, bind)) _exit(91);
    std::fprintf(stderr, "Unity upload buffer capped at 4 MiB\n");
    auto domain_get = managedFunction<void* (*)()>(lookup, "il2cpp_domain_get");
    auto assembly_open = managedFunction<void* (*)(void*, const char*)>(lookup, "il2cpp_domain_assembly_open");
    auto image_get = managedFunction<void* (*)(void*)>(lookup, "il2cpp_assembly_get_image");
    auto class_find = managedFunction<void* (*)(void*, const char*, const char*)>(lookup, "il2cpp_class_from_name");
    auto method_find = managedFunction<void* (*)(void*, const char*, int)>(lookup, "il2cpp_class_get_method_from_name");
    auto string_new = managedFunction<void* (*)(const char*)>(lookup, "il2cpp_string_new");
    auto invoke = managedFunction<void* (*)(void*, void*, void**, void**)>(lookup, "il2cpp_runtime_invoke");
    auto assembly = assembly_open(domain_get(), "Unity.Addressables");
    auto klass = assembly ? class_find(image_get(assembly), "UnityEngine.AddressableAssets.Initialization", "AddressablesRuntimeProperties") : nullptr;
    auto setter = klass ? method_find(klass, "SetPropertyValue", 2) : nullptr;
    if (!setter) { std::fprintf(stderr, "Missing Addressables runtime property setter\n"); _exit(91); }
    const char* properties[] = {"UnityEngine.Application.streamingAssetsPath", "UnityEngine.AddressableAssets.Addressables.RuntimePath"};
    const std::string paths[] = {asset_path, asset_path + "/aa"};
    for (unsigned i = 0; i < 2; ++i) {
        void* arguments[] = {string_new(properties[i]), string_new(paths[i].c_str())};
        void* exception = nullptr;
        invoke(setter, nullptr, arguments, &exception);
        if (exception) { std::fprintf(stderr, "Addressables property failed: %s\n", properties[i]); _exit(91); }
        std::fprintf(stderr, "Local asset property %s=%s\n", properties[i], paths[i].c_str());
    }
}

