#pragma once

static std::vector<std::pair<jlong, std::string>> shortcut_events;
static jlong shortcut_test_time = 1000;
static jobject shortcutInvoke(JNIEnv* jni, jclass, jlong handle, jstring name, jobjectArray arguments) {
    auto env = jnivm::ENV::FromJNIEnv(jni);
    auto method = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env, name);
    assert(method && *method == "onClick" && jni->GetArrayLength(arguments) == 1);
    auto text = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env, jni->GetObjectArrayElement(arguments, 0));
    shortcut_events.emplace_back(handle, text ? std::string(*text) : std::string("<null>"));
    return nullptr;
}

static void testAppShortcuts(JNIEnv* jni) {
    auto env = jnivm::ENV::FromJNIEnv(jni);
    auto helper = jni->FindClass("com/unity3d/player/ReflectionHelper");
    assert(jni->PushLocalFrame(32) == JNI_OK);
    auto type = jni->FindClass("com/voxelbusters/essentialkit/appshortcuts/AppShortcuts");
    auto constructor = jni->GetMethodID(type, "<init>", "(Landroid/app/Activity;)V");
    auto object = jni->NewObject(type, constructor, reinterpret_cast<jobject>(activity.get()));
    auto shortcuts = jnivm::JNITypes<std::shared_ptr<AppShortcuts>>::JNICast(env, object);
    assert(shortcuts && shortcuts->context == activity && !jni->ExceptionCheck());
    assert(jni->IsInstanceOf(object, jni->FindClass("com/voxelbusters/essentialkit/utilities/common/interfaces/IFeature")));
    auto name = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env, jni->CallObjectMethod(object, jni->GetMethodID(type, "getFeatureName", "()Ljava/lang/String;")));
    assert(name && *name == "App Shortcuts");
    auto listener_type = jni->FindClass("com/voxelbusters/essentialkit/appshortcuts/IAppShortcutClickListener");
    auto create = jni->GetStaticMethodID(helper, "newProxyInstance", "(Lcom/unity3d/player/UnityPlayer;JLjava/lang/Class;)Ljava/lang/Object;");
    auto listener = jni->CallStaticObjectMethod(helper, create, reinterpret_cast<jobject>(player.get()), static_cast<jlong>(201), listener_type);
    assert(jni->IsInstanceOf(listener, listener_type));
    auto initialize = jni->GetMethodID(type, "Initialize", "(Lcom/voxelbusters/essentialkit/appshortcuts/IAppShortcutClickListener;)V");
    auto launch = jni->GetStaticMethodID(type, "setLaunchedShortcut", "(Ljava/lang/String;)V");
    auto field = jni->GetStaticFieldID(type, "clickListener", "Lcom/voxelbusters/essentialkit/appshortcuts/IAppShortcutClickListener;");
    jni->CallVoidMethod(object, initialize, listener);
    assert(jni->IsSameObject(jni->GetStaticObjectField(type, field), listener));
    assert(shortcut_events.empty() && main_looper->messages.empty());
    auto identifier = jni->NewStringUTF("dive");
    jni->CallStaticVoidMethod(type, launch, identifier);
    jni->CallStaticVoidMethod(type, launch, nullptr);
    assert((shortcut_events == std::vector<std::pair<jlong, std::string>>{{201, "dive"}, {201, "<null>"}}));
    jni->SetStaticObjectField(type, field, nullptr);
    jni->CallStaticVoidMethod(type, launch, identifier);
    auto original_clock = uptimeMillis;
    uptimeMillis = [] { return shortcut_test_time; };
    jni->CallVoidMethod(object, initialize, listener);
    assert(shortcut_events.size() == 2 && main_looper->messages.size() == 1);
    shortcut_test_time += 99;
    drainMainLooper();
    assert(shortcut_events.size() == 2);
    auto replacement = jni->CallStaticObjectMethod(helper, create, reinterpret_cast<jobject>(player.get()), static_cast<jlong>(202), listener_type);
    jni->SetStaticObjectField(type, field, replacement);
    ++shortcut_test_time;
    drainMainLooper();
    assert(shortcut_events.size() == 3 && shortcut_events.back() == std::make_pair(static_cast<jlong>(202), std::string("dive")));
    assert(main_looper->messages.empty() && !jni->ExceptionCheck());
    uptimeMillis = original_clock;
    jni->SetStaticObjectField(type, field, nullptr);
    jni->CallStaticVoidMethod(type, launch, nullptr);
    jni->CallVoidMethod(object, initialize, nullptr);
    assert(!jni->ExceptionCheck() && !shortcut_listener && !launched_shortcut);
    jni->PopLocalFrame(nullptr);
    player->jobs.drain();
    puts("PASS AppShortcuts normal launch, typed callbacks, retained listener, and 100ms main-looper delivery");
}
