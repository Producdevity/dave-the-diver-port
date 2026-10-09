#pragma once

static std::vector<std::pair<jlong, std::string>> cloud_sync_events;
static std::function<void(JNIEnv*, jlong)> cloud_sync_callback;
static jobject cloudSyncInvoke(JNIEnv* jni, jclass, jlong handle, jstring name, jobjectArray arguments) {
    auto env = jnivm::ENV::FromJNIEnv(jni);
    auto method = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env, name);
    assert(method && *method == "onFailure" && jni->GetArrayLength(arguments) == 1);
    auto reason = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env, jni->GetObjectArrayElement(arguments, 0));
    assert(reason);
    cloud_sync_events.emplace_back(handle, *reason);
    if (cloud_sync_callback) cloud_sync_callback(jni, handle);
    return nullptr;
}

class CloudSyncAuthObserver : public AuthenticationListener {
public:
    int calls = 0;
    void signinFailed(jnivm::ENV*, std::shared_ptr<jnivm::String> reason) override {
        assert(reason && *reason == "Google Play Games services are unavailable on this platform.");
        ++calls;
    }
};

static void testCloudSync(JNIEnv* jni, const std::shared_ptr<CloudServices>& cloud) {
    assert(jni->PushLocalFrame(48) == JNI_OK);
    auto helper = jni->FindClass("com/unity3d/player/ReflectionHelper");
    auto type = jni->FindClass("com/voxelbusters/essentialkit/cloudservices/CloudServices");
    auto interface = jni->FindClass("com/voxelbusters/essentialkit/cloudservices/ICloudServices$ISyncronizeListener");
    auto create = jni->GetStaticMethodID(helper, "newProxyInstance", "(Lcom/unity3d/player/UnityPlayer;JLjava/lang/Class;)Ljava/lang/Object;");
    auto first = jni->CallStaticObjectMethod(helper, create, reinterpret_cast<jobject>(player.get()), static_cast<jlong>(701), interface);
    auto second = jni->CallStaticObjectMethod(helper, create, reinterpret_cast<jobject>(player.get()), static_cast<jlong>(702), interface);
    assert(first && second && jni->IsInstanceOf(first, interface) && jni->IsInstanceOf(second, interface));
    auto reflected = jni->CallStaticObjectMethod(helper,
        jni->GetStaticMethodID(helper, "getMethodID", "(Ljava/lang/Class;Ljava/lang/String;Ljava/lang/String;Z)Ljava/lang/reflect/Method;"),
        type, jni->NewStringUTF("synchronize"), jni->NewStringUTF("(Ljava/lang/Object;Z)V"), JNI_FALSE);
    assert(reflected && !jni->ExceptionCheck());
    auto synchronize = jni->FromReflectedMethod(reflected);
    auto default_sync = jni->GetMethodID(type, "synchronize", "(Lcom/voxelbusters/essentialkit/cloudservices/ICloudServices$ISyncronizeListener;)V");
    assert(default_sync && !jni->ExceptionCheck());
    auto object = reinterpret_cast<jobject>(static_cast<jnivm::Object*>(cloud.get()));
    const std::string prefix = "Unable to login to google play services : ";
    const std::string denied = prefix + "Not allowed to force relogin.";
    const std::string unavailable = prefix + "Google Play Games services are unavailable on this platform.";
    auto observer = std::make_shared<CloudSyncAuthObserver>();
    addAuthenticationListener(google_auth.get(), observer);
    const auto timestamp = cloud->last_sync_timestamp;
    const auto cache = cloud->local_preferences;
    cloud->read_dirty = cloud->write_dirty = true;
    jni->CallVoidMethod(object, synchronize, nullptr, JNI_FALSE);
    assert(!cloud->synchronizing && !cloud->initialise_listener && cloud_sync_events.empty());
    jni->CallVoidMethod(object, synchronize, first, JNI_FALSE);
    assert(cloud_sync_events.size() == 1 && cloud_sync_events.back() == std::make_pair(static_cast<jlong>(701), denied));
    ui_jobs.drain();
    assert(observer->calls == 0);

    cloud_sync_events.clear();
    jni->CallVoidMethod(object, default_sync, first);
    jni->CallVoidMethod(object, synchronize, first, JNI_TRUE);
    jni->CallVoidMethod(object, synchronize, second, JNI_FALSE);
    assert(cloud_sync_events.empty() && cloud->synchronizing && cloud->sync_listeners.size() == 3);
    ui_jobs.drain();
    assert((cloud_sync_events == std::vector<std::pair<jlong, std::string>>{{702, unavailable}, {701, unavailable}, {701, unavailable}}));
    assert(observer->calls == 1 && !cloud->synchronizing && !cloud->initialise_listener && cloud->sync_listeners.empty());

    cloud_sync_events.clear();
    cloud_sync_callback = [&](JNIEnv* caller, jlong handle) {
        if (handle == 701) caller->CallVoidMethod(object, synchronize, second, JNI_TRUE);
    };
    jni->CallVoidMethod(object, synchronize, first, JNI_FALSE);
    assert(cloud_sync_events.size() == 1 && cloud->synchronizing && cloud->initialise_listener);
    ui_jobs.drain();
    assert((cloud_sync_events == std::vector<std::pair<jlong, std::string>>{{701, denied}, {702, unavailable}}));
    assert(observer->calls == 2 && !cloud->synchronizing && !cloud->initialise_listener);

    cloud_sync_events.clear();
    cloud_sync_callback = [](JNIEnv* caller, jlong) {
        javaError(jnivm::ENV::FromJNIEnv(caller), "java/lang/IllegalStateException", "cloud callback fixture");
    };
    jni->CallVoidMethod(object, synchronize, first, JNI_TRUE);
    jni->CallVoidMethod(object, synchronize, second, JNI_TRUE);
    ui_jobs.drain();
    assert(jni->ExceptionCheck() && cloud_sync_events.size() == 1 && cloud_sync_events[0].first == 702);
    assert(cloud->sync_listeners.size() == 2 && !cloud->synchronizing && cloud->initialise_listener);
    jni->ExceptionClear();
    cloud_sync_callback = {};
    jni->CallVoidMethod(object, synchronize, nullptr, JNI_FALSE);
    assert(cloud_sync_events.size() == 3 && cloud_sync_events[1].first == 702 && cloud_sync_events[2].first == 701);
    assert(cloud->sync_listeners.empty() && !cloud->initialise_listener);

    const auto completed = cloud_sync_events.size();
    jni->CallVoidMethod(object, synchronize, first, JNI_TRUE);
    unity_proxy_lifecycle.finishLaunch();
    ui_jobs.drain();
    assert(cloud_sync_events.size() == completed && !cloud->synchronizing && cloud->sync_listeners.empty());
    assert(!cloud->initialise_listener && !cloud->current_player_id && !jni->ExceptionCheck());
    assert(cloud->last_sync_timestamp == timestamp && cloud->local_preferences == cache && cloud->read_dirty && cloud->write_dirty);
    {
        std::lock_guard<std::mutex> lock(google_auth->mutex);
        auto found = std::find(google_auth->listeners.begin(), google_auth->listeners.end(), observer);
        assert(found != google_auth->listeners.end());
        google_auth->listeners.erase(found);
    }
    jni->PopLocalFrame(nullptr);
    player->jobs.drain();
    puts("PASS cloud synchronize reflected overloads, null and duplicate listeners, unavailable auth, reverse callbacks, reentry, exceptions, stale player, preserved cache");
}
