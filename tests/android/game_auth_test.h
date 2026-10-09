#pragma once

static std::vector<jlong> auth_events;
static std::thread::id auth_callback_thread;
static jobject authInvoke(JNIEnv* jni, jclass, jlong handle, jstring name, jobjectArray arguments) {
    auto env = jnivm::ENV::FromJNIEnv(jni);
    auto method = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env, name);
    assert(method && jni->GetArrayLength(arguments) == 1);
    auto value = jni->GetObjectArrayElement(arguments, 0);
    if (handle == 503) assert(*method == "onFailed");
    else {
        assert(*method == "onFailure" && value);
        auto type = jni->FindClass("com/voxelbusters/essentialkit/utilities/common/ErrorInfo");
        assert(jni->IsInstanceOf(value, type));
        auto helper = jni->FindClass("com/unity3d/player/ReflectionHelper");
        auto reflected = jni->CallStaticObjectMethod(helper,
            jni->GetStaticMethodID(helper, "getMethodID", "(Ljava/lang/Class;Ljava/lang/String;Ljava/lang/String;Z)Ljava/lang/reflect/Method;"),
            type, jni->NewStringUTF("getClass"), jni->NewStringUTF("()Ljava/lang/Object;"), JNI_FALSE);
        assert(reflected && !jni->ExceptionCheck());
        assert(jni->IsSameObject(jni->CallObjectMethod(value, jni->FromReflectedMethod(reflected)), type));
        assert(!jni->CallBooleanMethod(type, jni->GetMethodID(jni->FindClass("java/lang/Class"), "isArray", "()Z")));
        assert(jni->CallIntMethod(value, jni->GetMethodID(type, "getCode", "()I")) == 0);
        auto description = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env,
            jni->CallObjectMethod(value, jni->GetMethodID(type, "toString", "()Ljava/lang/String;")));
        assert(description && *description == "[code=0, description=Google Play Games services are unavailable on this platform.]");
        value = jni->CallObjectMethod(value, jni->GetMethodID(type, "getDescription", "()Ljava/lang/String;"));
    }
    auto reason = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env, value);
    assert(reason && *reason == "Google Play Games services are unavailable on this platform.");
    auth_events.push_back(handle);
    auth_callback_thread = std::this_thread::get_id();
    return nullptr;
}

static void testGameAuthentication(JNIEnv* jni, const std::shared_ptr<CloudServices>& cloud) {
    assert(jni->PushLocalFrame(32) == JNI_OK);
    auto env = jnivm::ENV::FromJNIEnv(jni);
    auto helper = jni->FindClass("com/unity3d/player/ReflectionHelper");
    auto create = jni->GetStaticMethodID(helper, "newProxyInstance", "(Lcom/unity3d/player/UnityPlayer;JLjava/lang/Class;)Ljava/lang/Object;");
    auto interface = jni->FindClass("com/voxelbusters/essentialkit/gameservices/IGameServices$IPlayerAuthenticationListener");
    auto first = jni->CallStaticObjectMethod(helper, create, reinterpret_cast<jobject>(player.get()), static_cast<jlong>(501), interface);
    auto second = jni->CallStaticObjectMethod(helper, create, reinterpret_cast<jobject>(player.get()), static_cast<jlong>(502), interface);
    assert(jni->IsInstanceOf(first, interface) && jni->IsInstanceOf(second, interface));
    auto cloud_interface = jni->FindClass("com/voxelbusters/essentialkit/cloudservices/ICloudServices$IInitialiseListener");
    auto pending = jni->CallStaticObjectMethod(helper, create, reinterpret_cast<jobject>(player.get()), static_cast<jlong>(503), cloud_interface);
    cloud->initialise_listener = jnivm::JNITypes<std::shared_ptr<CloudInitialiseListener>>::JNICast(env, pending);
    cloud->current_player_id = std::make_shared<jnivm::String>("previous-fixture-player");
    auto game_type = jni->FindClass("com/voxelbusters/essentialkit/gameservices/GameServices");
    auto game = jni->NewObject(game_type, jni->GetMethodID(game_type, "<init>", "(Landroid/content/Context;)V"), reinterpret_cast<jobject>(activity.get()));
    auto authenticate = jni->GetMethodID(game_type, "authenticate", "(ZLcom/voxelbusters/essentialkit/gameservices/IGameServices$IPlayerAuthenticationListener;)V");
    const auto subscribers = google_auth->listeners.size();
    jni->CallVoidMethod(game, authenticate, JNI_FALSE, first);
    jni->CallVoidMethod(game, authenticate, JNI_TRUE, second);
    assert(auth_events.empty() && cloud->current_player_id && cloud->initialise_listener);
    assert(google_auth->listeners.size() == subscribers + 1);
    auto auth_type = jni->FindClass("com/voxelbusters/essentialkit/socialauth/GoogleAuth");
    auto auth = reinterpret_cast<jobject>(google_auth.get());
    assert(!jni->CallBooleanMethod(auth, jni->GetMethodID(auth_type, "isSignedIn", "()Z")));
    assert(!jni->CallObjectMethod(auth, jni->GetMethodID(auth_type, "getPlayerId", "()Ljava/lang/String;")));
    ui_jobs.drain();
    assert((auth_events == std::vector<jlong>{503, 502, 502}));
    assert(auth_callback_thread == std::this_thread::get_id());
    assert(!cloud->current_player_id && !cloud->initialise_listener && !cloud->read_dirty && !cloud->write_dirty);
    assert(!jni->ExceptionCheck());
    jni->CallVoidMethod(game, authenticate, JNI_FALSE, nullptr);
    ui_jobs.drain();
    assert(auth_events.size() == 3);
    auto removed = jnivm::JNITypes<std::shared_ptr<GameServices>>::JNICast(env, game);
    removed->listener = jnivm::JNITypes<std::shared_ptr<PlayerAuthenticationListener>>::JNICast(env, second);
    jni->CallVoidMethod(auth, jni->GetMethodID(auth_type, "RemoveListener", "(Lcom/voxelbusters/essentialkit/socialauth/IAuthenticationListener;)V"), game);
    jni->CallVoidMethod(auth, jni->GetMethodID(auth_type, "Authenticate", "(Z)V"), JNI_FALSE);
    ui_jobs.drain();
    assert(auth_events.size() == 3 && google_auth->listeners.size() == subscribers);
    jni->CallVoidMethod(game, authenticate, JNI_FALSE, second);
    unity_proxy_lifecycle.finishLaunch();
    ui_jobs.drain();
    assert(auth_events.size() == 3 && !jni->ExceptionCheck());
    jni->CallVoidMethod(auth, jni->GetMethodID(auth_type, "RemoveListener", "(Lcom/voxelbusters/essentialkit/socialauth/IAuthenticationListener;)V"), game);
    removed->listener.reset();
    removed.reset();
    jni->PopLocalFrame(nullptr);
    player->jobs.drain();
    puts("PASS optional Play Games failure, shared cloud dispatch, async listener replacement, null and removed subscribers, unloaded player");
}
