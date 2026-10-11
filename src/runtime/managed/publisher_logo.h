#pragma once
#include "player_settings.h"

static bool completeUnavailablePublisherLogo(ManagedLookup lookup) {
    auto domain = managedFunction<void* (*)()>(lookup, "il2cpp_domain_get")();
    auto assembly_open = managedFunction<void* (*)(void*, const char*)>(lookup, "il2cpp_domain_assembly_open");
    auto image_get = managedFunction<void* (*)(void*)>(lookup, "il2cpp_assembly_get_image");
    auto class_find = managedFunction<void* (*)(void*, const char*, const char*)>(lookup, "il2cpp_class_from_name");
    auto method_find = managedFunction<void* (*)(void*, const char*, int)>(lookup, "il2cpp_class_get_method_from_name");
    auto field_find = managedFunction<void* (*)(void*, const char*)>(lookup, "il2cpp_class_get_field_from_name");
    auto field_get = managedFunction<void (*)(void*, void*, void*)>(lookup, "il2cpp_field_get_value");
    auto class_type = managedFunction<void* (*)(void*)>(lookup, "il2cpp_class_get_type");
    auto type_object = managedFunction<void* (*)(void*)>(lookup, "il2cpp_type_get_object");
    auto object_class = managedFunction<void* (*)(void*)>(lookup, "il2cpp_object_get_class");
    auto string_length = managedFunction<int (*)(void*)>(lookup, "il2cpp_string_length");
    auto string_chars = managedFunction<const uint16_t* (*)(void*)>(lookup, "il2cpp_string_chars");
    auto invoke = managedFunction<void* (*)(void*, void*, void**, void**)>(lookup, "il2cpp_runtime_invoke");
    auto find = [&](const char* assembly, const char* space, const char* name) -> void* {
        auto loaded = assembly_open(domain, assembly);
        return loaded ? class_find(image_get(loaded), space, name) : nullptr;
    };
    auto logo = find("Assembly-CSharp", "", "LogoManager");
    auto object = find("UnityEngine.CoreModule", "UnityEngine", "Object");
    if (!logo || !object) return false;
    auto locate = method_find(object, "FindObjectOfType", 2);
    if (!locate) return false;
    unsigned char include = 0;
    void* arguments[] = {type_object(class_type(logo)), &include};
    void* exception = nullptr;
    auto instance = invoke(locate, nullptr, arguments, &exception);
    if (exception || !instance) return false;
    auto field = field_find(logo, "videoPlayer");
    void* video = nullptr;
    if (field) field_get(instance, field, &video);
    if (!video) return false;
    auto video_class = object_class(video);
    auto get_clip = method_find(video_class, "get_clip", 0);
    auto get_name = method_find(object, "get_name", 0);
    if (!get_clip || !get_name) return false;
    auto clip = invoke(get_clip, video, nullptr, &exception);
    if (exception || !clip) return false;
    auto name = invoke(get_name, clip, nullptr, &exception);
    constexpr char expected[] = "MintRocket_Splash_Movie";
    if (exception || !name || string_length(name) != sizeof(expected) - 1) return false;
    auto chars = string_chars(name);
    for (unsigned i = 0; i < sizeof(expected) - 1; ++i) if (chars[i] != expected[i]) return false;
    auto listener = field_find(video_class, "loopPointReached");
    void* callback = nullptr;
    if (listener) field_get(video, listener, &callback);
    if (!callback) return false;
    auto complete = method_find(object_class(callback), "Invoke", 1);
    if (!complete) return false;
    void* parameters[] = {video};
    invoke(complete, callback, parameters, &exception);
    if (exception) { std::fprintf(stderr, "Publisher logo callback failed\n"); _exit(91); }
    std::fprintf(stderr, "Publisher splash completed through registered video callback; video playback remains unavailable\n");
    return true;
}

