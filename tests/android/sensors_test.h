#pragma once

static void testSensors(JNIEnv* jni) {
    assert(jni->PushLocalFrame(32) == JNI_OK);
    auto previous = sensor_inventory;
    int inventory = 0, queries = 0;
    sensor_inventory = [&] { ++queries; return inventory; };
    const auto context = jni->FindClass("android/content/Context");
    auto service_name = jni->GetStaticObjectField(context, jni->GetStaticFieldID(context, "SENSOR_SERVICE", "Ljava/lang/String;"));
    const auto service = jni->GetMethodID(context, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
    auto manager = jni->CallObjectMethod(reinterpret_cast<jobject>(activity.get()), service, service_name);
    const auto manager_type = jni->FindClass("android/hardware/SensorManager");
    assert(manager && jni->IsInstanceOf(manager, manager_type));
    assert(jni->IsSameObject(manager, jni->CallObjectMethod(reinterpret_cast<jobject>(activity.get()), service, service_name)));
    const auto type = jni->FindClass("android/hardware/Sensor");
    auto accelerometer = jni->GetStaticIntField(type, jni->GetStaticFieldID(type, "TYPE_ACCELEROMETER", "I"));
    assert(accelerometer == 1);
    const auto get_default = jni->GetMethodID(manager_type, "getDefaultSensor", "(I)Landroid/hardware/Sensor;");
    for (jint kind : {accelerometer, 4, 11}) {
        assert(!jni->CallObjectMethod(manager, get_default, kind));
        assert(!jni->ExceptionCheck());
    }
    for (int count : {-1, 1}) {
        inventory = count;
        assert(!jni->CallObjectMethod(manager, get_default, accelerometer));
        assert(jni->ExceptionCheck());
        auto error = jni->ExceptionOccurred();
        jni->ExceptionClear();
        assert(jni->IsInstanceOf(error, jni->FindClass(count < 0 ? "java/lang/IllegalStateException" : "java/lang/UnsupportedOperationException")));
    }
    assert(queries == 5);
    auto player_type = jni->GetObjectClass(reinterpret_cast<jobject>(player.get()));
    auto toggle = jni->GetMethodID(player_type, "toggleGyroscopeSensor", "(Z)V");
    assert(toggle);
    inventory = 0;
    for (jboolean enabled : {JNI_TRUE, JNI_FALSE, JNI_TRUE, JNI_FALSE}) {
        jni->CallVoidMethod(reinterpret_cast<jobject>(player.get()), toggle, enabled);
        assert(!jni->ExceptionCheck());
    }
    for (int count : {-1, 1}) {
        inventory = count;
        jni->CallVoidMethod(reinterpret_cast<jobject>(player.get()), toggle, JNI_TRUE);
        assert(jni->ExceptionCheck());
        auto error = jni->ExceptionOccurred();
        jni->ExceptionClear();
        assert(jni->IsInstanceOf(error, jni->FindClass(count < 0 ? "java/lang/IllegalStateException" : "java/lang/UnsupportedOperationException")));
    }
    assert(queries == 11);
    sensor_inventory = std::move(previous);
    jni->PopLocalFrame(nullptr);
    puts("PASS Java sensor lookup uses firmware inventory; missing sensors absent and unavailable/nonempty backends fail explicitly");
}
