#pragma once
#include "player_settings.h"
#include <vector>
#include <sys/mman.h>
#include <unistd.h>

namespace VolumeRegistry {
struct Candidate { const char* assembly; const char* space; const char* name; uint32_t token; };
static const Candidate candidates[] = {
    {"Assembly-CSharp.dll", "", "VerticalBlur", 0x20025e3},
    {"Assembly-CSharp.dll", "JDLC.Rendering", "JungleCloudShadowSettings", 0x2005060},
    {"Unity.RenderPipelines.Core.Runtime.dll", "UnityEngine.Rendering", "ProbeVolumesOptions", 0x200013f},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "Bloom", 0x20000b6},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "ChannelMixer", 0x20000e6},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "ChromaticAberration", 0x20000e7},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "ColorAdjustments", 0x20000e8},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "ColorCurves", 0x20000e9},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "ColorLookup", 0x20000ea},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "DepthOfField", 0x20000ec},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "FilmGrain", 0x20000ef},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "LensDistortion", 0x20000f1},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "LiftGammaGain", 0x20000f2},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "MotionBlur", 0x20000f5},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "PaniniProjection", 0x20000f8},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "ScreenSpaceLensFlare", 0x20000fa},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "ShadowsMidtonesHighlights", 0x20000fc},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "SplitToning", 0x20000fd},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "Tonemapping", 0x2000101},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "Vignette", 0x2000105},
    {"Unity.RenderPipelines.Universal.Runtime.dll", "UnityEngine.Rendering.Universal", "WhiteBalance", 0x2000106},
    {"sc.posteffects.runtime.dll", "SCPE", "AmbientOcclusion2D", 0x2000004},
    {"sc.posteffects.runtime.dll", "SCPE", "BlackBars", 0x2000008},
    {"sc.posteffects.runtime.dll", "SCPE", "Blur", 0x200000d},
    {"sc.posteffects.runtime.dll", "SCPE", "Caustics", 0x2000013},
    {"sc.posteffects.runtime.dll", "SCPE", "CloudShadows", 0x2000017},
    {"sc.posteffects.runtime.dll", "SCPE", "ColorSplit", 0x200001a},
    {"sc.posteffects.runtime.dll", "SCPE", "Colorize", 0x200001f},
    {"sc.posteffects.runtime.dll", "SCPE", "Danger", 0x2000027},
    {"sc.posteffects.runtime.dll", "SCPE", "Dithering", 0x200002a},
    {"sc.posteffects.runtime.dll", "SCPE", "DoubleVision", 0x200002d},
    {"sc.posteffects.runtime.dll", "SCPE", "EdgeDetection", 0x2000032},
    {"sc.posteffects.runtime.dll", "SCPE", "Fog", 0x200003b},
    {"sc.posteffects.runtime.dll", "SCPE", "Gradient", 0x2000045},
    {"sc.posteffects.runtime.dll", "SCPE", "HueShift3D", 0x200004c},
    {"sc.posteffects.runtime.dll", "SCPE", "Kaleidoscope", 0x2000053},
    {"sc.posteffects.runtime.dll", "SCPE", "Kuwahara", 0x2000056},
    {"sc.posteffects.runtime.dll", "SCPE", "LUT", 0x200005b},
    {"sc.posteffects.runtime.dll", "SCPE", "LensFlares", 0x2000060},
    {"sc.posteffects.runtime.dll", "SCPE", "LightStreaks", 0x2000064},
    {"sc.posteffects.runtime.dll", "SCPE", "Mosaic", 0x200006a},
    {"sc.posteffects.runtime.dll", "SCPE", "Overlay", 0x200006f},
    {"sc.posteffects.runtime.dll", "SCPE", "Pixelize", 0x2000074},
    {"sc.posteffects.runtime.dll", "SCPE", "Posterize", 0x200007b},
    {"sc.posteffects.runtime.dll", "SCPE", "RadialBlur", 0x200007e},
    {"sc.posteffects.runtime.dll", "SCPE", "Refraction", 0x2000081},
    {"sc.posteffects.runtime.dll", "SCPE", "Ripples", 0x2000084},
    {"sc.posteffects.runtime.dll", "SCPE", "Scanlines", 0x2000089},
    {"sc.posteffects.runtime.dll", "SCPE", "Sharpen", 0x2000090},
    {"sc.posteffects.runtime.dll", "SCPE", "Sketch", 0x2000095},
    {"sc.posteffects.runtime.dll", "SCPE", "SpeedLines", 0x200009c},
    {"sc.posteffects.runtime.dll", "SCPE", "Sunshafts", 0x20000a0},
    {"sc.posteffects.runtime.dll", "SCPE", "TiltShift", 0x20000ac},
    {"sc.posteffects.runtime.dll", "SCPE", "Transition", 0x20000b4},
    {"sc.posteffects.runtime.dll", "SCPE", "TubeDistortion", 0x20000b7}
};
static ManagedLookup lookup;
static void load(void* manager, void* pipeline, void*) {
    auto fail = [](int line) { std::fprintf(stderr, "Volume registry failed line=%d\n", line); _exit(91); };
    auto domain = managedFunction<void* (*)()>(lookup, "il2cpp_domain_get")();
    auto open = managedFunction<void* (*)(void*, const char*)>(lookup, "il2cpp_domain_assembly_open");
    auto image = managedFunction<void* (*)(void*)>(lookup, "il2cpp_assembly_get_image");
    auto find = managedFunction<void* (*)(void*, const char*, const char*)>(lookup, "il2cpp_class_from_name");
    auto method = managedFunction<void* (*)(void*, const char*, int)>(lookup, "il2cpp_class_get_method_from_name");
    auto invoke = managedFunction<void* (*)(void*, void*, void**, void**)>(lookup, "il2cpp_runtime_invoke");
    auto unbox = managedFunction<void* (*)(void*)>(lookup, "il2cpp_object_unbox");
    auto corlib = managedFunction<void* (*)()>(lookup, "il2cpp_get_corlib")();
    auto object_class = managedFunction<void* (*)(void*)>(lookup, "il2cpp_object_get_class");
    auto array_length = managedFunction<uintptr_t (*)(void*)>(lookup, "il2cpp_array_length");
    auto string_length = managedFunction<int (*)(void*)>(lookup, "il2cpp_string_length");
    auto string_chars = managedFunction<const uint16_t* (*)(void*)>(lookup, "il2cpp_string_chars");
    auto class_type = managedFunction<void* (*)(void*)>(lookup, "il2cpp_class_get_type");
    auto type_object = managedFunction<void* (*)(void*)>(lookup, "il2cpp_type_get_object");
    auto token = managedFunction<uint32_t (*)(void*)>(lookup, "il2cpp_class_get_type_token");
    auto flags = managedFunction<uint32_t (*)(void*)>(lookup, "il2cpp_class_get_flags");
    auto derives = managedFunction<bool (*)(void*, void*, bool)>(lookup, "il2cpp_class_is_subclass_of");
    auto retain = managedFunction<uintptr_t (*)(void*, unsigned char)>(lookup, "il2cpp_gchandle_new");
    auto release = managedFunction<void (*)(uintptr_t)>(lookup, "il2cpp_gchandle_free");
    auto call = [&](void* fn, void* object, void** arguments = nullptr) {
        if (!fn) fail(__LINE__);
        void* exception = nullptr;
        auto value = invoke(fn, object, arguments, &exception);
        if (exception) fail(__LINE__);
        return value;
    };
    auto core = image(open(domain, "Unity.RenderPipelines.Core.Runtime"));
    auto unity = image(open(domain, "UnityEngine.CoreModule"));
    auto volume = find(core, "UnityEngine.Rendering", "VolumeComponent");
    auto attribute = find(unity, "UnityEngine.Rendering", "SupportedOnRenderPipelineAttribute");
    auto supported = method(attribute, "IsTypeSupportedOnRenderPipeline", 2);
    auto legacy = method(object_class(manager), "IsSupportedByObsoleteVolumeComponentMenuForRenderPipeline", 2);
    auto setter = method(object_class(manager), "set_baseComponentTypeArray", 1);
    if (!volume || !supported || !legacy || !setter || !pipeline) fail(__LINE__);
    auto app_domain = find(corlib, "System", "AppDomain");
    auto current = call(method(app_domain, "get_CurrentDomain", 0), nullptr);
    auto assemblies = call(method(app_domain, "GetAssemblies", 0), current);
    if (!assemblies || array_length(assemblies) > 1000) fail(__LINE__);
    auto assemblies_handle = retain(assemblies, 0);
    if (!assemblies_handle) fail(__LINE__);
    auto entries = reinterpret_cast<void**>(static_cast<unsigned char*>(assemblies) + 32);
    std::vector<void*> accepted;
    size_t matched = 0;
    for (uintptr_t i = 0; i < array_length(assemblies); ++i) {
        auto full_name = call(method(object_class(entries[i]), "get_FullName", 0), entries[i]);
        if (!full_name || string_length(full_name) > 4096) fail(__LINE__);
        std::string label;
        auto chars = string_chars(full_name);
        for (int c = 0; c < string_length(full_name) && chars[c] != ','; ++c) {
            if (chars[c] >= 128) fail(__LINE__);
            label += char(chars[c]);
        }
        label += ".dll";
        for (const auto& candidate : candidates) {
            if (label != candidate.assembly) continue;
            ++matched;
            auto assembly = open(domain, candidate.assembly);
            if (!assembly) fail(__LINE__);
            auto klass = find(image(assembly), candidate.space, candidate.name);
            if (!klass || token(klass) != candidate.token || (flags(klass) & 0x80) || !derives(klass, volume, false)) fail(__LINE__);
            auto type = type_object(class_type(klass));
            void* arguments[] = {type, pipeline};
            auto value = call(supported, nullptr, arguments);
            if (!value) fail(__LINE__);
            bool include = *static_cast<unsigned char*>(unbox(value));
            if (!include) {
                value = call(legacy, manager, arguments);
                if (!value) fail(__LINE__);
                include = *static_cast<unsigned char*>(unbox(value));
            }
            std::fprintf(stderr, "Volume candidate %s.%s included=%d\n", candidate.space, candidate.name, include);
            if (include) accepted.push_back(type);
        }
    }
    if (matched != sizeof(candidates) / sizeof(candidates[0]) || accepted.empty()) fail(__LINE__);
    auto array_new = managedFunction<void* (*)(void*, uintptr_t)>(lookup, "il2cpp_array_new");
    auto barrier = managedFunction<void (*)(void*, void**, void*)>(lookup, "il2cpp_gc_wbarrier_set_field");
    auto array = array_new(find(corlib, "System", "Type"), accepted.size());
    if (!array) fail(__LINE__);
    auto handle = retain(array, 0);
    if (!handle) fail(__LINE__);
    auto values = reinterpret_cast<void**>(static_cast<unsigned char*>(array) + 32);
    for (size_t i = 0; i < accepted.size(); ++i) barrier(array, values + i, accepted[i]);
    void* arguments[] = {array};
    call(setter, manager, arguments);
    auto field = managedFunction<void* (*)(void*, const char*)>(lookup, "il2cpp_class_get_field_from_name");
    auto read = managedFunction<void (*)(void*, void*, void*)>(lookup, "il2cpp_field_get_value");
    auto destination = field(object_class(manager), "m_BaseComponentTypeArray");
    void* stored = nullptr;
    if (!destination) fail(__LINE__);
    read(manager, destination, &stored);
    if (stored != array) fail(__LINE__);
    release(handle); release(assemblies_handle);
    std::fprintf(stderr, "Volume registry matched=%zu supported=%zu; original pipeline predicates retained\n", matched, accepted.size());
}
static void install(ManagedLookup symbols) {
    lookup = symbols;
    auto init = reinterpret_cast<uintptr_t>(lookup("il2cpp_init"));
    if (!init) _exit(91);
    auto code = reinterpret_cast<unsigned char*>(init - 0x5bd45b4 + 0xc2ab5b0);
    static constexpr unsigned char expected[] = { 0xff, 0x03, 0x02, 0xd1, 0xfe, 0x67, 0x04, 0xa9, 0xf8, 0x5f, 0x05, 0xa9, 0xf6, 0x57, 0x06, 0xa9, 0xf4, 0x4f, 0x07, 0xa9, 0xb6, 0xcb, 0x00, 0xd0, 0x35, 0x89, 0x00, 0xb0, 0xf4, 0x03, 0x01, 0xaa, 0xc8, 0x36, 0x4c, 0x39, 0xb5, 0xfa, 0x43, 0xf9, 0xf3, 0x03, 0x00, 0xaa, 0xe8, 0x04, 0x00, 0x37, 0x20, 0x89, 0x00, 0xb0, 0x00, 0xfc, 0x43, 0xf9, 0x0b, 0x88, 0x64, 0x96, 0x00, 0x81, 0x00, 0xb0 };
    if (std::memcmp(code, expected, sizeof(expected))) _exit(91);
    struct Patch { uint32_t load, branch; uintptr_t target; };
    const Patch patch{0x58000050, 0xd61f0200, reinterpret_cast<uintptr_t>(&load)};
    const auto size = sysconf(_SC_PAGESIZE);
    if (size <= 0 || (size & (size - 1))) _exit(91);
    auto page = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(code) & ~(uintptr_t(size) - 1));
    if (reinterpret_cast<uintptr_t>(code) + sizeof(patch) > reinterpret_cast<uintptr_t>(page) + size) _exit(91);
    if (mprotect(page, size, PROT_READ | PROT_WRITE | PROT_EXEC)) _exit(91);
    std::memcpy(code, &patch, sizeof(patch));
    __builtin___clear_cache(reinterpret_cast<char*>(code), reinterpret_cast<char*>(code + sizeof(patch)));
    if (mprotect(page, size, PROT_READ | PROT_EXEC)) _exit(91);
    std::fprintf(stderr, "Volume registry installed before first Unity frame\n");
}
}
