#pragma once
#include "player_settings.h"
#include <vector>
#include <utility>

static void configureMaterialAdapters(ManagedLookup lookup) {
    auto fail = [](int line) { std::fprintf(stderr, "Material adapter setup failed line=%d\n", line); _exit(91); };
    auto domain = managedFunction<void* (*)()>(lookup, "il2cpp_domain_get")();
    auto open = managedFunction<void* (*)(void*, const char*)>(lookup, "il2cpp_domain_assembly_open");
    auto image = managedFunction<void* (*)(void*)>(lookup, "il2cpp_assembly_get_image");
    auto find = managedFunction<void* (*)(void*, const char*, const char*)>(lookup, "il2cpp_class_from_name");
    auto method = managedFunction<void* (*)(void*, const char*, int)>(lookup, "il2cpp_class_get_method_from_name");
    auto invoke = managedFunction<void* (*)(void*, void*, void**, void**)>(lookup, "il2cpp_runtime_invoke");
    auto unbox = managedFunction<void* (*)(void*)>(lookup, "il2cpp_object_unbox");
    auto class_type = managedFunction<void* (*)(void*)>(lookup, "il2cpp_class_get_type");
    auto type_object = managedFunction<void* (*)(void*)>(lookup, "il2cpp_type_get_object");
    auto field = managedFunction<void* (*)(void*, const char*)>(lookup, "il2cpp_class_get_field_from_name");
    auto field_type = managedFunction<void* (*)(void*)>(lookup, "il2cpp_field_get_type");
    auto type_class = managedFunction<void* (*)(void*)>(lookup, "il2cpp_class_from_type");
    auto read = managedFunction<void (*)(void*, void*)>(lookup, "il2cpp_field_static_get_value");
    auto write = managedFunction<void (*)(void*, void*)>(lookup, "il2cpp_field_static_set_value");
    auto retain = managedFunction<uintptr_t (*)(void*, unsigned char)>(lookup, "il2cpp_gchandle_new");
    auto release = managedFunction<void (*)(uintptr_t)>(lookup, "il2cpp_gchandle_free");
    auto array_type = managedFunction<void* (*)(void*, unsigned)>(lookup, "il2cpp_array_class_get");
    auto object_new = managedFunction<void* (*)(void*)>(lookup, "il2cpp_object_new");
    auto name = managedFunction<const char* (*)(void*)>(lookup, "il2cpp_class_get_name");
    auto nested = managedFunction<void* (*)(void*, void**)>(lookup, "il2cpp_class_get_nested_types");
    auto token = managedFunction<uint32_t (*)(void*)>(lookup, "il2cpp_class_get_type_token");
    auto assembly = open(domain, "SoftMask");
    if (!assembly) fail(__LINE__);
    auto source = image(assembly);
    auto registry = find(source, "SoftMasking", "MaterialReplacer");
    auto contract = find(source, "SoftMasking", "IMaterialReplacer");
    auto predicate = method(registry, "IsMaterialReplacerType", 1);
    auto create = method(registry, "TryCreateInstance", 1);
    auto cache = field(registry, "_globalReplacers");
    if (!registry || !contract || !predicate || !create || !cache) fail(__LINE__);
    auto collection = type_class(field_type(cache));
    auto items = field(collection, "_items");
    if (std::strcmp(name(collection), "List`1") || !items || type_class(field_type(items)) != array_type(contract, 1)) fail(__LINE__);
    void* existing = nullptr;
    read(cache, &existing);
    if (existing) { std::fprintf(stderr, "Material adapter cache was already initialized; refusing late replacement\n"); fail(__LINE__); }
    void* candidates[] = {find(source, "SoftMasking", "MaterialReplacerChain"), nullptr, find(source, "SoftMasking.TextMeshPro", "MaterialReplacer")};
    auto mask = find(source, "SoftMasking", "SoftMask");
    void* cursor = nullptr;
    void* child = nullptr;
    while (mask && (child = nested(mask, &cursor)))
        if (!std::strcmp(name(child), "MaterialReplacerImpl")) candidates[1] = child;
    const uint32_t expected[] = {0x0200000c, 0x02000014, 0x0200001f};
    std::vector<std::pair<void*, uintptr_t>> adapters;
    for (size_t i = 0; i < 3; ++i) {
        auto klass = candidates[i];
        if (!klass || token(klass) != expected[i]) fail(__LINE__);
        void* arguments[] = {type_object(class_type(klass))};
        void* exception = nullptr;
        auto accepted = invoke(predicate, nullptr, arguments, &exception);
        if (!accepted || exception) fail(__LINE__);
        const bool included = *static_cast<unsigned char*>(unbox(accepted));
        std::fprintf(stderr, "Material adapter candidate token=%x type=%s included=%d\n", expected[i], name(klass), included);
        if (!included) continue;
        auto adapter = invoke(create, nullptr, arguments, &exception);
        if (!adapter || exception) fail(__LINE__);
        auto handle = retain(adapter, 0);
        if (!handle) fail(__LINE__);
        adapters.emplace_back(adapter, handle);
    }
    if (adapters.empty()) fail(__LINE__);
    auto list = object_new(collection);
    if (!list) fail(__LINE__);
    auto handle = retain(list, 0);
    if (!handle) fail(__LINE__);
    auto constructor = method(collection, ".ctor", 0);
    auto add = method(collection, "Add", 1);
    auto count = method(collection, "get_Count", 0);
    if (!constructor || !add || !count) fail(__LINE__);
    void* exception = nullptr;
    invoke(constructor, list, nullptr, &exception);
    if (exception) fail(__LINE__);
    for (auto& adapter : adapters) {
        void* arguments[] = {adapter.first};
        invoke(add, list, arguments, &exception);
        if (exception) fail(__LINE__);
    }
    auto size = invoke(count, list, nullptr, &exception);
    if (!size || exception || *static_cast<int*>(unbox(size)) != static_cast<int>(adapters.size())) fail(__LINE__);
    // This Unity build takes reference values directly in the static field setter.
    write(cache, list);
    read(cache, &existing);
    if (existing != list) fail(__LINE__);
    for (auto& adapter : adapters) release(adapter.second);
    release(handle);
    std::fprintf(stderr, "Material adapters registered=%zu; original predicate and constructors retained\n", adapters.size());
}
