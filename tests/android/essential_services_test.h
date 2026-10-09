#pragma once

static void testEssentialServices(JNIEnv* jni) {
    assert(jni->PushLocalFrame(32) == JNI_OK);
    auto env = jnivm::ENV::FromJNIEnv(jni);
    auto helper = jni->FindClass("com/unity3d/player/ReflectionHelper");
    auto find = jni->GetStaticMethodID(helper, "getConstructorID", "(Ljava/lang/Class;Ljava/lang/String;)Ljava/lang/reflect/Constructor;");
    const auto listeners_before = google_auth->listeners.size();
    for (const char* name : {"com/voxelbusters/essentialkit/gameservices/GameServices", "com/voxelbusters/essentialkit/taskservices/TaskServices"}) {
        auto type = jni->FindClass(name);
        auto reflected = jni->CallStaticObjectMethod(helper, find, type, jni->NewStringUTF("(Landroid.app.Activity;)V"));
        assert(reflected && !jni->ExceptionCheck());
        auto constructor = jni->FromReflectedMethod(reflected);
        auto object = jni->NewObject(type, constructor, reinterpret_cast<jobject>(activity.get()));
        assert(object && !jni->ExceptionCheck());
        auto feature = jni->CallObjectMethod(object, jni->GetMethodID(type, "getFeatureName", "()Ljava/lang/String;"));
        auto text = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env, feature);
        if (std::string(name).find("gameservices") != std::string::npos) {
            auto game = jnivm::JNITypes<std::shared_ptr<GameServices>>::JNICast(env, object);
            assert(game && game->context == activity && text && *text == "Game Services");
            auto empty = jnivm::JNITypes<std::shared_ptr<GameServices>>::JNICast(env, jni->NewObject(type, constructor, nullptr));
            assert(empty && !empty->context);
        } else {
            auto task = jnivm::JNITypes<std::shared_ptr<TaskServices>>::JNICast(env, object);
            assert(task && task->task_manager && task->task_manager->context == activity && text && *text == "Task Services");
            auto empty = jnivm::JNITypes<std::shared_ptr<TaskServices>>::JNICast(env, jni->NewObject(type, constructor, nullptr));
            assert(empty && empty->task_manager && !empty->task_manager->context);
        }
    }
    assert(google_auth->listeners.size() == listeners_before && !jni->ExceptionCheck());
    jni->PopLocalFrame(nullptr);
    puts("PASS GameServices and TaskServices reflected construction without authentication or scheduled work");
}
