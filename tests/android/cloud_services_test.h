#pragma once

static std::vector<std::string> cloud_events;
static jobject cloudInvoke(JNIEnv* jni, jclass, jlong handle, jstring name, jobjectArray arguments) {
    auto env = jnivm::ENV::FromJNIEnv(jni);
    auto method = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env, name);
    assert(method && *method == "onChange");
    jobject value;
    if (handle == 301) {
        assert(jni->GetArrayLength(arguments) == 2 && !jni->GetObjectArrayElement(arguments, 0));
        auto keys = reinterpret_cast<jobjectArray>(jni->GetObjectArrayElement(arguments, 1));
        assert(keys && jni->GetArrayLength(keys) == 1);
        value = jni->GetObjectArrayElement(keys, 0);
    } else {
        assert(handle == 302 && jni->GetArrayLength(arguments) == 1);
        value = jni->GetObjectArrayElement(arguments, 0);
    }
    auto text = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env, value);
    cloud_events.emplace_back(text ? std::string(*text) : std::string("<null>"));
    return nullptr;
}

static void testCloudServices(JNIEnv* jni) {
    char temporary[] = "/tmp/dave-cloud-XXXXXX";
    assert(mkdtemp(temporary));
    const std::filesystem::path root = temporary;
    std::filesystem::create_directory(root / "shared_prefs");
    const auto cache = root / "shared_prefs/CloudServicesLocalCopy.xml";
    const std::string original = "<?xml version=\"1.0\"?><map><string name=\"progress\">preserved</string><long name=\"cpnp-snapshot-tag-key\" value=\"987\"/></map>";
    std::ofstream(cache) << original;
    const std::string old_home = getenv("HOME");
    assert(setenv("HOME", temporary, 1) == 0);
    assert(jni->PushLocalFrame(32) == JNI_OK);
    auto env = jnivm::ENV::FromJNIEnv(jni);
    auto type = jni->FindClass("com/voxelbusters/essentialkit/cloudservices/CloudServices");
    auto helper = jni->FindClass("com/unity3d/player/ReflectionHelper");
    auto reflected = jni->CallStaticObjectMethod(helper,
        jni->GetStaticMethodID(helper, "getConstructorID", "(Ljava/lang/Class;Ljava/lang/String;)Ljava/lang/reflect/Constructor;"), type,
        jni->NewStringUTF("(Landroid.app.Activity;)V"));
    assert(reflected && !jni->ExceptionCheck());
    auto constructor = jni->FromReflectedMethod(reflected);
    const auto before = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    auto object = jni->NewObject(type, constructor, reinterpret_cast<jobject>(activity.get()));
    auto cloud = jnivm::JNITypes<std::shared_ptr<CloudServices>>::JNICast(env, object);
    const auto after = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    assert(cloud && cloud->context == activity && cloud->snapshot_loader_context == activity);
    assert(cloud->last_sync_timestamp >= before && cloud->last_sync_timestamp <= after);
    assert(!cloud->read_dirty && !cloud->write_dirty && !cloud->auth.expired());
    assert(google_auth && google_auth->context == activity && google_auth->listeners.size() == 1);
    auto store = cloud->local_preferences->store;
    assert(std::get<std::string>(*store->get("progress")) == "preserved");
    assert(std::get<int64_t>(*store->get("cpnp-snapshot-tag-key")) == 987);
    addAuthenticationListener(google_auth.get(), cloud);
    assert(google_auth->listeners.size() == 1);
    auto second = jnivm::JNITypes<std::shared_ptr<CloudServices>>::JNICast(env, jni->NewObject(type, constructor, reinterpret_cast<jobject>(activity.get())));
    assert(second && second->local_preferences == cloud->local_preferences && second->auth.lock() == cloud->auth.lock());
    assert(google_auth->listeners.size() == 2);
    auto create = jni->GetStaticMethodID(helper, "newProxyInstance", "(Lcom/unity3d/player/UnityPlayer;JLjava/lang/Class;)Ljava/lang/Object;");
    auto external_type = jni->FindClass("com/voxelbusters/essentialkit/cloudservices/ICloudServices$IExternalDataChangedListener");
    auto user_type = jni->FindClass("com/voxelbusters/essentialkit/cloudservices/ICloudServices$IOnUserChangedListener");
    auto external = jni->CallStaticObjectMethod(helper, create, reinterpret_cast<jobject>(player.get()), static_cast<jlong>(301), external_type);
    auto user = jni->CallStaticObjectMethod(helper, create, reinterpret_cast<jobject>(player.get()), static_cast<jlong>(302), user_type);
    assert(jni->IsInstanceOf(external, external_type) && jni->IsInstanceOf(user, user_type));
    auto set_external = jni->GetMethodID(type, "setExternalDataChangedListener", "(Lcom/voxelbusters/essentialkit/cloudservices/ICloudServices$IExternalDataChangedListener;)V");
    auto set_user = jni->GetMethodID(type, "setUserChangedListener", "(Lcom/voxelbusters/essentialkit/cloudservices/ICloudServices$IOnUserChangedListener;)V");
    jni->CallVoidMethod(object, set_external, external);
    jni->CallVoidMethod(object, set_user, user);
    assert(cloud->external_listener && cloud->user_listener && cloud_events.empty());
    auto key = jni->NewStringUTF("progress");
    auto keys = jni->NewObjectArray(1, jni->FindClass("java/lang/String"), key);
    jni->CallVoidMethod(external, jni->GetMethodID(external_type, "onChange", "(Lcom/voxelbusters/essentialkit/cloudservices/ExternalChangeReason;[Ljava/lang/String;)V"), nullptr, keys);
    jni->CallVoidMethod(user, jni->GetMethodID(user_type, "onChange", "(Ljava/lang/String;)V"), key);
    assert((cloud_events == std::vector<std::string>{"progress", "progress"}));
    jni->CallVoidMethod(object, set_external, nullptr);
    jni->CallVoidMethod(object, set_user, nullptr);
    assert(!cloud->external_listener && !cloud->user_listener && !jni->ExceptionCheck());
    assert(!jni->NewObject(type, constructor, nullptr) && jni->ExceptionCheck());
    jni->ExceptionClear();
    testGameAuthentication(jni, cloud);
    testCloudSync(jni, cloud);
    std::ifstream file(cache);
    assert(std::string(std::istreambuf_iterator<char>(file), {}) == original);
    google_auth->listeners.clear();
    cloud.reset(); second.reset();
    jni->PopLocalFrame(nullptr);
    player->jobs.drain();
    assert(setenv("HOME", old_home.c_str(), 1) == 0);
    std::filesystem::remove_all(root);
    puts("PASS CloudServices reflected construction, unchanged local cache, shared auth registration, and typed listener callbacks");
}
