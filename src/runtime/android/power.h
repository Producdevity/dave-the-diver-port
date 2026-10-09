#pragma once

class PowerManager : public jnivm::Object {};

static void registerPower(jnivm::ENV* env) {
    auto type = env->GetClass<PowerManager>("android/os/PowerManager");
    auto service = std::make_shared<PowerManager>();
    service->clazz = type;
    system_services["power"] = service;
    env->GetClass("android/content/Context")->HookGetterFunction(env, "POWER_SERVICE", [] { return std::make_shared<jnivm::String>("power"); });
    // CFWs do not expose Android's Power HAL sustained-performance mode.
    type->HookInstanceFunction(env, "isSustainedPerformanceModeSupported", []() -> jboolean { return JNI_FALSE; });
}
