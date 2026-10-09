#pragma once
static void testLofeltHaptics(JNIEnv* jni) {
    assert(jni->PushLocalFrame(32) == JNI_OK);
    auto previous = input_backend;
    input_backend = [] { std::vector<DaveInputDevice> devices(1); devices.front().rumble_support = 1; return devices; };
    auto type = jni->FindClass("com/lofelt/haptics/LofeltHaptics");
    auto object = jni->NewObject(type, jni->GetMethodID(type, "<init>", "(Landroid/content/Context;)V"), reinterpret_cast<jobject>(activity.get()));
    assert(object && !jni->ExceptionCheck());
    assert(!jni->CallBooleanMethod(object, jni->GetMethodID(type, "deviceMeetsMinimumRequirements", "()Z")));
    assert(jni->CallLongMethod(object, jni->GetMethodID(type, "getControllerHandle", "()J")) == 0);
    assert(jni->CallFloatMethod(object, jni->GetMethodID(type, "getClipDuration", "()F")) == 0);
    jni->CallVoidMethod(object, jni->GetMethodID(type, "load", "([B)V"), nullptr);
    jni->CallVoidMethod(object, jni->GetMethodID(type, "seek", "(F)V"), 1.0);
    jni->CallVoidMethod(object, jni->GetMethodID(type, "loop", "(Z)V"), JNI_TRUE);
    jni->CallVoidMethod(object, jni->GetMethodID(type, "setAmplitudeMultiplication", "(F)V"), 0.5);
    jni->CallVoidMethod(object, jni->GetMethodID(type, "stop", "()V"));
    assert(!jni->ExceptionCheck());
    jni->CallVoidMethod(object, jni->GetMethodID(type, "play", "()V"));
    auto error = jni->ExceptionOccurred();
    jni->ExceptionClear();
    assert(error && jni->IsInstanceOf(error, jni->FindClass("java/lang/RuntimeException")));
    auto log_type = jni->FindClass("android/util/Log");
    auto format_error = jni->GetStaticMethodID(log_type, "getStackTraceString", "(Ljava/lang/Throwable;)Ljava/lang/String;");
    auto description = static_cast<jstring>(jni->CallStaticObjectMethod(log_type, format_error, error));
    const char* text = jni->GetStringUTFChars(description, nullptr);
    assert(text && std::strstr(text, "minimum requirements") && std::strstr(text, "RuntimeException"));
    jni->ReleaseStringUTFChars(description, text);
    auto empty = static_cast<jstring>(jni->CallStaticObjectMethod(log_type, format_error, nullptr));
    assert(jni->GetStringLength(empty) == 0 && !jni->ExceptionCheck());
    auto pattern_type = jni->FindClass("com/lofelt/haptics/HapticPatterns");
    auto pattern = jni->NewObject(pattern_type, jni->GetMethodID(pattern_type, "<init>", "(Landroid/content/Context;)V"), reinterpret_cast<jobject>(activity.get()));
    jni->CallVoidMethod(pattern, jni->GetMethodID(pattern_type, "playMaximumAmplitudePattern", "([F)V"), nullptr);
    jni->CallVoidMethod(pattern, jni->GetMethodID(pattern_type, "stopPattern", "()V"));
    assert(pattern && !jni->ExceptionCheck());
    input_backend = std::move(previous);
    jni->PopLocalFrame(nullptr);
    puts("PASS Lofelt unsupported device initialization, zero handle, guarded operations and playback exception");
}
