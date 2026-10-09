#pragma once

class Vibrator : public jnivm::Object {};

static void registerVibrator(jnivm::ENV* env) {
    auto type = env->GetClass<Vibrator>("android/os/Vibrator");
    type->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object")}; };
    auto vibrator = std::make_shared<Vibrator>();
    vibrator->clazz = type;
    system_services["vibrator"] = vibrator;
    env->GetClass("android/content/Context")->HookGetterFunction(env, "VIBRATOR_SERVICE", [] { return std::make_shared<jnivm::String>("vibrator"); });
    // Controller rumble is separate from the unimplemented Android waveform service.
    type->HookInstanceFunction(env, "hasVibrator", []() -> jboolean { return JNI_FALSE; });
    type->HookInstanceFunction(env, "hasAmplitudeControl", []() -> jboolean { return JNI_FALSE; });
}
