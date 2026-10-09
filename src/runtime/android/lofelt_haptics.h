#pragma once

class LofeltHaptics : public jnivm::Object {};
class HapticPatterns : public jnivm::Object {};

static void registerLofeltHaptics(jnivm::ENV* env) {
    auto type = env->GetClass<LofeltHaptics>("com/lofelt/haptics/LofeltHaptics");
    type->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object")}; };
    type->Hook(env, "<init>", [](jnivm::ENV* e, std::shared_ptr<Context> context) -> std::shared_ptr<LofeltHaptics> {
        if (!context) { javaError(e, "java/lang/NullPointerException", "null haptics context"); return nullptr; }
        auto value = std::make_shared<LofeltHaptics>();
        value->clazz = e->GetClass("com/lofelt/haptics/LofeltHaptics");
        std::fprintf(stderr, "Lofelt haptics: no Android amplitude-controlled vibrator\n");
        return value;
    });
    type->Hook(env, "deviceSupportsMinimumPlatformVersion", []() -> jboolean { return androidApiLevel() >= 26; });
    // SDL controller rumble does not provide Android's amplitude-controlled vibrator.
    type->HookInstanceFunction(env, "deviceMeetsMinimumRequirements", []() -> jboolean { return JNI_FALSE; });
    type->HookInstanceFunction(env, "getControllerHandle", []() -> jlong { return 0; });
    type->HookInstanceFunction(env, "getClipDuration", []() -> jfloat { return 0; });
    type->HookInstanceFunction(env, "load", [](std::shared_ptr<jnivm::Array<jbyte>>) {});
    type->HookInstanceFunction(env, "stop", [] {});
    type->HookInstanceFunction(env, "seek", [](jfloat) {});
    type->HookInstanceFunction(env, "loop", [](jboolean) {});
    type->HookInstanceFunction(env, "setAmplitudeMultiplication", [](jfloat) {});
    type->HookInstanceFunction(env, "play", [](jnivm::ENV* e) { javaError(e, "java/lang/RuntimeException", "Device does not meet the minimum requirements for Lofelt haptics"); });
    auto patterns = env->GetClass<HapticPatterns>("com/lofelt/haptics/HapticPatterns");
    patterns->baseclasses = type->baseclasses;
    patterns->Hook(env, "<init>", [](jnivm::ENV* e, std::shared_ptr<Context> context) -> std::shared_ptr<HapticPatterns> {
        if (!context) { javaError(e, "java/lang/NullPointerException", "null haptic patterns context"); return nullptr; }
        auto value = std::make_shared<HapticPatterns>();
        value->clazz = e->GetClass("com/lofelt/haptics/HapticPatterns");
        return value;
    });
    patterns->HookInstanceFunction(env, "playMaximumAmplitudePattern", [](std::shared_ptr<jnivm::Array<jfloat>>) {});
    patterns->HookInstanceFunction(env, "stopPattern", [] {});
}
