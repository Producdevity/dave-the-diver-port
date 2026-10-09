#pragma once

static void testVibrator(JNIEnv* jni) {
    assert(jni->PushLocalFrame(32) == JNI_OK);
    auto previous = input_backend;
    static std::vector<DaveInputDevice> devices;
    devices.clear();
    input_backend = [] { return devices; };
    auto context = jni->FindClass("android/content/Context");
    auto service_name = jni->GetStaticObjectField(context, jni->GetStaticFieldID(context, "VIBRATOR_SERVICE", "Ljava/lang/String;"));
    auto service = jni->GetMethodID(context, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
    auto object = jni->CallObjectMethod(reinterpret_cast<jobject>(activity.get()), service, service_name);
    auto type = jni->FindClass("android/os/Vibrator");
    assert(object && jni->IsInstanceOf(object, type));
    auto has = jni->GetMethodID(type, "hasVibrator", "()Z");
    assert(jni->CallBooleanMethod(object, has) == JNI_FALSE && !jni->ExceptionCheck());
    devices.emplace_back();
    for (int support : {-1, 0, 1}) {
        devices.front().rumble_support = support;
        assert(jni->CallBooleanMethod(object, has) == JNI_FALSE && !jni->ExceptionCheck());
        assert(jni->CallBooleanMethod(object, jni->GetMethodID(type, "hasAmplitudeControl", "()Z")) == JNI_FALSE && !jni->ExceptionCheck());
    }
    input_backend = std::move(previous);
    jni->PopLocalFrame(nullptr);
    puts("PASS Android waveform service stays unavailable independently of controller rumble");
}
