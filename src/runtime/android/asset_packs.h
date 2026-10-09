#pragma once

class PackQueryCallback : public virtual jnivm::Object {};
class PackDownloadCallback : public virtual jnivm::Object {};
class CorePackCallbacks : public PackQueryCallback, public PackDownloadCallback {};
class PackListener : public jnivm::Object {
public:
    std::shared_ptr<PackDownloadCallback> callback;
};
class AssetDelivery : public jnivm::Object {
public:
    std::mutex mutex;
    std::vector<std::shared_ptr<PackListener>> listeners;
};
static std::shared_ptr<AssetDelivery> asset_delivery;

static std::string localPack(const std::string& name) {
    std::string path, sentinel;
    if (name == "UnityDataAssetPack") {
        path = assets->root.substr(0, assets->root.find_last_of('/')) + "/UnityDataAssetPack/assets";
        sentinel = path + "/bin/Data/datapack.unity3d";
    } else if (name == "UnityStreamingAssetsPack") {
        path = assets->root;
        sentinel = path + "/aa/settings.json";
    } else if (name == "UnityTextureCompressionsAssetPack") {
        path = assets->root;
        sentinel = path + "/bin/Data/data.unity3d";
    } else return "";
    struct stat status{};
    return !stat(sentinel.c_str(), &status) && S_ISREG(status.st_mode) && status.st_size > 0 &&
        access(sentinel.c_str(), R_OK) == 0 ? path : "";
}

static void reportPack(const std::shared_ptr<CorePackCallbacks>& callback, const std::shared_ptr<jnivm::String>& name) {
    const bool present = name && !localPack(*name).empty();
    const jint state = present ? 4 : 8;
    const jint error = present ? 0 : -2;
    std::fprintf(stderr, "Local asset pack %s state=%d error=%d\n", name ? name->c_str() : "<null>", state, error);
    auto env = vm->GetEnv();
    auto jni = env->GetJNIEnv();
    if (jni->PushLocalFrame(8)) _exit(91);
    auto text = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::ToJNIType(env.get(), name);
    using Notify = void (*)(JNIEnv*, jobject, jstring, jint, jint);
    registeredNative<Notify>("com/unity3d/player/UnityCoreAssetPacksStatusCallbacks", "nativeStatusQueryResult", "(Ljava/lang/String;II)V")(
        jni, reinterpret_cast<jobject>(static_cast<jnivm::Object*>(callback.get())), text, state, error);
    jni->PopLocalFrame(nullptr);
    if (jni->ExceptionCheck()) { jni->ExceptionDescribe(); _exit(91); }
}

static void registerAssetPacks(jnivm::ENV* env) {
    env->GetClass<PackQueryCallback>("com/unity3d/player/IAssetPackManagerStatusQueryCallback");
    env->GetClass<PackDownloadCallback>("com/unity3d/player/IAssetPackManagerDownloadStatusCallback");
    auto callbacks = env->GetClass<CorePackCallbacks>("com/unity3d/player/UnityCoreAssetPacksStatusCallbacks");
    callbacks->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{
        e->GetClass("com/unity3d/player/IAssetPackManagerStatusQueryCallback"),
        e->GetClass("com/unity3d/player/IAssetPackManagerDownloadStatusCallback")}; };
    callbacks->Hook(env, "<init>", []() { return std::make_shared<CorePackCallbacks>(); });
    env->GetClass<PackListener>("com/portmaster/runtime/AssetPackListener");
    auto delivery = env->GetClass<AssetDelivery>("com/unity3d/player/PlayAssetDeliveryUnityWrapper");
    delivery->Hook(env, "init", [](jnivm::ENV* e, std::shared_ptr<UnityPlayer> owner, std::shared_ptr<Context>) {
        if (asset_delivery || owner != player) { javaError(e, "java/lang/IllegalStateException", "asset delivery already initialized or wrong player"); return std::shared_ptr<AssetDelivery>{}; }
        asset_delivery = std::make_shared<AssetDelivery>();
        asset_delivery->clazz = e->GetClass("com/unity3d/player/PlayAssetDeliveryUnityWrapper");
        return asset_delivery;
    });
    // The local asset-delivery implementation provides the wrapper API without Play services.
    delivery->HookInstanceFunction(env, "playCoreApiMissing", []() -> jboolean { return JNI_FALSE; });
    delivery->Hook(env, "getInstance", [](jnivm::ENV* e) {
        if (!asset_delivery) javaError(e, "java/lang/IllegalStateException", "asset delivery not initialized");
        return asset_delivery;
    });
    delivery->HookInstanceFunction(env, "getAssetPackPath", [](std::shared_ptr<jnivm::String> name) {
        return std::make_shared<jnivm::String>(name ? localPack(*name) : "");
    });
    delivery->HookInstanceFunction(env, "getAssetPackState", [](jnivm::ENV* e, AssetDelivery*, std::shared_ptr<jnivm::String> name, std::shared_ptr<PackQueryCallback> callback) {
        auto core = std::dynamic_pointer_cast<CorePackCallbacks>(callback);
        if (!name || !core) { javaError(e, "java/lang/IllegalArgumentException", "invalid asset query"); return; }
        player->jobs.invoke([core, name] { reportPack(core, name); });
    });
    delivery->HookInstanceFunction(env, "getAssetPackStates", [](jnivm::ENV* e, AssetDelivery*, std::shared_ptr<jnivm::Array<jnivm::String>> names, std::shared_ptr<PackQueryCallback> callback) {
        auto core = std::dynamic_pointer_cast<CorePackCallbacks>(callback);
        if (!names || !core) { javaError(e, "java/lang/IllegalArgumentException", "invalid asset queries"); return; }
        player->jobs.invoke([core, names] {
            for (jsize i = 0; i < names->getSize(); ++i) reportPack(core, static_cast<std::shared_ptr<jnivm::String>>((*names)[i]));
        });
    });
    delivery->HookInstanceFunction(env, "registerDownloadStatusListener", [](jnivm::ENV* e, AssetDelivery* self, std::shared_ptr<PackDownloadCallback> callback) -> std::shared_ptr<jnivm::Object> {
        if (!callback) { javaError(e, "java/lang/NullPointerException", "null asset listener"); return nullptr; }
        auto listener = std::make_shared<PackListener>();
        listener->clazz = e->GetClass("com/portmaster/runtime/AssetPackListener");
        listener->callback = callback;
        std::lock_guard<std::mutex> lock(self->mutex);
        self->listeners.push_back(listener);
        return listener;
    });
    delivery->HookInstanceFunction(env, "unregisterDownloadStatusListener", [](AssetDelivery* self, std::shared_ptr<jnivm::Object> listener) {
        std::lock_guard<std::mutex> lock(self->mutex);
        self->listeners.erase(std::remove_if(self->listeners.begin(), self->listeners.end(), [&](const auto& item) { return item == listener; }), self->listeners.end());
    });
}
