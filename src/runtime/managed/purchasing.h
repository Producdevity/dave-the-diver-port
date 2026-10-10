#pragma once
#include "player_settings.h"
#include "../android/runtime.h"

static void finishUnavailablePurchasing(ManagedLookup lookup) {
    if (!dave_android_billing_unavailable()) return;
    auto domain = managedFunction<void* (*)()>(lookup, "il2cpp_domain_get")();
    auto open = managedFunction<void* (*)(void*, const char*)>(lookup, "il2cpp_domain_assembly_open");
    auto image = managedFunction<void* (*)(void*)>(lookup, "il2cpp_assembly_get_image");
    auto find = managedFunction<void* (*)(void*, const char*, const char*)>(lookup, "il2cpp_class_from_name");
    auto field = managedFunction<void* (*)(void*, const char*)>(lookup, "il2cpp_class_get_field_from_name");
    auto read = managedFunction<void (*)(void*, void*, void*)>(lookup, "il2cpp_field_get_value");
    auto read_static = managedFunction<void (*)(void*, void*)>(lookup, "il2cpp_field_static_get_value");
    auto object_class = managedFunction<void* (*)(void*)>(lookup, "il2cpp_object_get_class");
    auto method = managedFunction<void* (*)(void*, const char*, int)>(lookup, "il2cpp_class_get_method_from_name");
    auto parameter = managedFunction<void* (*)(void*, uint32_t)>(lookup, "il2cpp_method_get_param");
    auto type_class = managedFunction<void* (*)(void*)>(lookup, "il2cpp_class_from_type");
    auto string = managedFunction<void* (*)(const char*)>(lookup, "il2cpp_string_new");
    auto invoke = managedFunction<void* (*)(void*, void*, void**, void**)>(lookup, "il2cpp_runtime_invoke");
    auto assembly = open(domain, "Assembly-CSharp");
    auto manager_type = assembly ? find(image(assembly), "Dave.SDK", "SDKManager") : nullptr;
    auto sdk_type = assembly ? find(image(assembly), "Dave.SDK", "GlobalSDK") : nullptr;
    auto instance_field = manager_type ? field(manager_type, "instance") : nullptr;
    auto sdk_field = manager_type ? field(manager_type, "sdk") : nullptr;
    if (!instance_field || !sdk_field || !sdk_type) _exit(91);
    void* manager = nullptr;
    read_static(instance_field, &manager);
    if (!manager) return;
    void* sdk = nullptr;
    read(manager, sdk_field, &sdk);
    if (!sdk || object_class(sdk) != sdk_type) return;
    auto initializing_field = field(sdk_type, "initializing");
    auto initialized_field = field(sdk_type, "initialized");
    auto pending_field = field(sdk_type, "initialization");
    auto store_field = field(sdk_type, "storeController");
    auto failed = method(sdk_type, "OnInitializeFailed", 2);
    if (!initializing_field || !initialized_field || !pending_field || !store_field || !failed) _exit(91);
    unsigned char initializing = 0, initialized = 0;
    void* pending = nullptr;
    void* store_before = nullptr;
    read(sdk, initializing_field, &initializing);
    read(sdk, initialized_field, &initialized);
    read(sdk, pending_field, &pending);
    read(sdk, store_field, &store_before);
    if (!initializing || initialized || !pending) return;
    auto reason_type = type_class(parameter(failed, 0));
    auto reason_field = reason_type ? field(reason_type, "PurchasingUnavailable") : nullptr;
    if (!reason_field) _exit(91);
    int reason = -1;
    read_static(reason_field, &reason);
    void* args[] = {&reason, string("Google Play billing is unavailable on this device.")};
    void* exception = nullptr;
    invoke(failed, sdk, args, &exception);
    void* store_after = nullptr;
    read(sdk, initializing_field, &initializing);
    read(sdk, initialized_field, &initialized);
    read(sdk, store_field, &store_after);
    if (exception || initializing || initialized || store_before != store_after) _exit(91);
    std::fprintf(stderr, "Offline purchasing: original initialization failure completed, reason=%d, store unchanged\n", reason);
}
