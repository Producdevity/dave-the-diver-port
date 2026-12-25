#pragma once

class ExternalChangeReason : public jnivm::Object {};
class CloudExternalDataListener : public virtual jnivm::Object {};
class CloudExternalDataProxy : public InterfaceProxy, public CloudExternalDataListener {};
class CloudUserListener : public virtual jnivm::Object {};
class CloudUserProxy : public InterfaceProxy, public CloudUserListener {};
class CloudInitialiseListener : public virtual jnivm::Object {
public:
    virtual void failed(jnivm::ENV*, std::shared_ptr<jnivm::String>) = 0;
};
class CloudInitialiseProxy : public InterfaceProxy, public CloudInitialiseListener {
public:
    void failed(jnivm::ENV* env, std::shared_ptr<jnivm::String> reason) override {
        auto arguments = std::make_shared<jnivm::Array<jnivm::Object>>(1);
        (*arguments)[0] = reason;
        invokeProxy(env, this, "com/voxelbusters/essentialkit/cloudservices/ICloudServices$IInitialiseListener",
            "onFailed", "(Ljava/lang/String;)V", arguments);
    }
};
class CloudSyncListener : public virtual jnivm::Object {};
class CloudSyncProxy : public InterfaceProxy, public CloudSyncListener {};
class CloudServices;
class CloudSyncInitialise : public CloudInitialiseListener {
public:
    std::weak_ptr<CloudServices> owner;
    void failed(jnivm::ENV*, std::shared_ptr<jnivm::String>) override;
};
class CloudServices : public EssentialFeature, public AuthenticationListener {
public:
    std::mutex mutex;
    std::shared_ptr<Context> context, snapshot_loader_context;
    std::shared_ptr<SharedPreferences> local_preferences;
    std::weak_ptr<GoogleAuth> auth;
    jlong last_sync_timestamp = 0;
    bool read_dirty = false, write_dirty = false;
    std::shared_ptr<CloudExternalDataListener> external_listener;
    std::shared_ptr<CloudUserListener> user_listener;
    std::shared_ptr<CloudInitialiseListener> initialise_listener;
    std::shared_ptr<jnivm::String> current_player_id;
    bool synchronizing = false;
    std::vector<std::shared_ptr<CloudSyncListener>> sync_listeners;

    void signinFailed(jnivm::ENV* env, std::shared_ptr<jnivm::String> reason) override {
        std::shared_ptr<CloudInitialiseListener> current;
        {
            std::lock_guard<std::mutex> lock(mutex);
            current_player_id.reset();
            current = initialise_listener;
        }
        if (current) {
            current->failed(env, std::move(reason));
            if (env->current_exception) return;
        }
        std::lock_guard<std::mutex> lock(mutex);
        if (initialise_listener == current) initialise_listener.reset();
    }

    void syncFailed(jnivm::ENV* env, std::shared_ptr<jnivm::String> reason) {
        std::vector<std::shared_ptr<CloudSyncListener>> completed;
        {
            std::lock_guard<std::mutex> lock(mutex);
            synchronizing = false;
            completed.swap(sync_listeners);
        }
        auto arguments = std::make_shared<jnivm::Array<jnivm::Object>>(1);
        (*arguments)[0] = reason;
        std::fprintf(stderr, "CloudServices: synchronization failed, callbacks=%zu, local cache retained\n", completed.size());
        // The completed batch is detached first so that callbacks can start another request.
        for (size_t remaining = completed.size(); remaining; --remaining) {
            invokeProxy(env, dynamic_cast<InterfaceProxy*>(completed[remaining - 1].get()),
                "com/voxelbusters/essentialkit/cloudservices/ICloudServices$ISyncronizeListener", "onFailure", "(Ljava/lang/String;)V", arguments);
            if (env->current_exception) {
                std::lock_guard<std::mutex> lock(mutex);
                sync_listeners.insert(sync_listeners.begin(), completed.begin(), completed.begin() + remaining);
                return;
            }
        }
    }
};

void CloudSyncInitialise::failed(jnivm::ENV* env, std::shared_ptr<jnivm::String> reason) {
    if (auto cloud = owner.lock()) cloud->syncFailed(env, std::make_shared<jnivm::String>(
        "Unable to login to google play services : " + (reason ? std::string(*reason) : "null")));
}

static void synchronizeCloud(jnivm::ENV* env, CloudServices* self, std::shared_ptr<CloudSyncListener> listener, jboolean force) {
    {
        std::lock_guard<std::mutex> lock(self->mutex);
        if (listener) self->sync_listeners.push_back(std::move(listener));
        if (self->synchronizing) return;
        self->synchronizing = true;
        auto initialiser = std::make_shared<CloudSyncInitialise>();
        initialiser->clazz = env->GetClass("com/voxelbusters/essentialkit/cloudservices/b");
        initialiser->owner = std::dynamic_pointer_cast<CloudServices>(self->shared_from_this());
        self->initialise_listener = initialiser;
    }
    if (!force) {
        self->signinFailed(env, std::make_shared<jnivm::String>("Not allowed to force relogin."));
        return;
    }
    if (!std::dynamic_pointer_cast<Activity>(self->context)) {
        javaError(env, "java/lang/ClassCastException", "CloudServices authentication requires an Activity"); return;
    }
    auto auth = self->auth.lock();
    if (!auth) { javaError(env, "java/lang/IllegalStateException", "CloudServices authentication instance expired"); return; }
    ui_jobs.invoke([auth, force] { authenticateUnavailable(auth.get(), force); });
}

static void registerCloudServices(jnivm::ENV* env) {
    const char* external = "com/voxelbusters/essentialkit/cloudservices/ICloudServices$IExternalDataChangedListener";
    const char* user = "com/voxelbusters/essentialkit/cloudservices/ICloudServices$IOnUserChangedListener";
    registerInterfaceProxy<CloudExternalDataListener, CloudExternalDataProxy>(env, external, "com/portmaster/runtime/CloudExternalDataProxy");
    registerInterfaceProxy<CloudUserListener, CloudUserProxy>(env, user, "com/portmaster/runtime/CloudUserProxy");
    const char* initialise = "com/voxelbusters/essentialkit/cloudservices/ICloudServices$IInitialiseListener";
    registerInterfaceProxy<CloudInitialiseListener, CloudInitialiseProxy>(env, initialise, "com/portmaster/runtime/CloudInitialiseProxy");
    env->GetClass(initialise)->HookInstanceFunction(env, "onFailed", [](jnivm::ENV* e, CloudInitialiseListener* self, std::shared_ptr<jnivm::String> reason) {
        self->failed(e, std::move(reason));
    });
    env->GetClass<CloudSyncInitialise>("com/voxelbusters/essentialkit/cloudservices/b")->baseclasses = [](jnivm::ENV* e) {
        return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object"),
            e->GetClass("com/voxelbusters/essentialkit/cloudservices/ICloudServices$IInitialiseListener")};
    };
    const char* sync = "com/voxelbusters/essentialkit/cloudservices/ICloudServices$ISyncronizeListener";
    registerInterfaceProxy<CloudSyncListener, CloudSyncProxy>(env, sync, "com/portmaster/runtime/CloudSyncProxy");
    env->GetClass(sync)->HookInstanceFunction(env, "onFailure", [](jnivm::ENV* e, CloudSyncListener* self, std::shared_ptr<jnivm::String> reason) {
        auto arguments = std::make_shared<jnivm::Array<jnivm::Object>>(1);
        (*arguments)[0] = reason;
        invokeProxy(e, dynamic_cast<InterfaceProxy*>(self), "com/voxelbusters/essentialkit/cloudservices/ICloudServices$ISyncronizeListener",
            "onFailure", "(Ljava/lang/String;)V", arguments);
    });
    env->GetClass(sync)->HookInstanceFunction(env, "onSuccess", [](jnivm::ENV* e, CloudSyncListener* self) {
        invokeProxy(e, dynamic_cast<InterfaceProxy*>(self), "com/voxelbusters/essentialkit/cloudservices/ICloudServices$ISyncronizeListener",
            "onSuccess", "()V", nullptr);
    });
    env->GetClass<ExternalChangeReason>("com/voxelbusters/essentialkit/cloudservices/ExternalChangeReason");
    env->GetClass(external)->HookInstanceFunction(env, "onChange", [](jnivm::ENV* e, CloudExternalDataListener* self,
            std::shared_ptr<ExternalChangeReason> reason, std::shared_ptr<jnivm::Array<jnivm::String>> keys) {
        auto arguments = std::make_shared<jnivm::Array<jnivm::Object>>(2);
        (*arguments)[0] = reason;
        (*arguments)[1] = keys;
        invokeProxy(e, dynamic_cast<InterfaceProxy*>(self), "com/voxelbusters/essentialkit/cloudservices/ICloudServices$IExternalDataChangedListener", "onChange",
            "(Lcom/voxelbusters/essentialkit/cloudservices/ExternalChangeReason;[Ljava/lang/String;)V", arguments);
    });
    env->GetClass(user)->HookInstanceFunction(env, "onChange", [](jnivm::ENV* e, CloudUserListener* self, std::shared_ptr<jnivm::String> identifier) {
        auto arguments = std::make_shared<jnivm::Array<jnivm::Object>>(1);
        (*arguments)[0] = identifier;
        invokeProxy(e, dynamic_cast<InterfaceProxy*>(self), "com/voxelbusters/essentialkit/cloudservices/ICloudServices$IOnUserChangedListener", "onChange", "(Ljava/lang/String;)V", arguments);
    });
    auto type = env->GetClass<CloudServices>("com/voxelbusters/essentialkit/cloudservices/CloudServices");
    type->baseclasses = [](jnivm::ENV* e) {
        return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object"),
            e->GetClass("com/voxelbusters/essentialkit/utilities/common/interfaces/IFeature"),
            e->GetClass("com/voxelbusters/essentialkit/socialauth/IAuthenticationListener")};
    };
    type->Hook(env, "<init>", [](jnivm::ENV* e, std::shared_ptr<Context> context) -> std::shared_ptr<CloudServices> {
        if (!context) { javaError(e, "java/lang/NullPointerException", "null cloud services context"); return nullptr; }
        auto result = std::make_shared<CloudServices>();
        result->clazz = e->GetClass("com/voxelbusters/essentialkit/cloudservices/CloudServices");
        result->context = context;
        result->last_sync_timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        result->local_preferences = openPreferences(e, context.get(), std::make_shared<jnivm::String>("CloudServicesLocalCopy"), 0);
        if (!result->local_preferences) return nullptr;
        result->snapshot_loader_context = context;
        auto auth = getGoogleAuth(e, context);
        // The static auth singleton retains subscribers; avoid a C++ ownership cycle.
        result->auth = auth;
        addAuthenticationListener(auth.get(), result);
        std::fprintf(stderr, "CloudServices: retained local snapshot and auth listener\n");
        return result;
    });
    type->HookInstanceFunction(env, "getFeatureName", [] { return std::make_shared<jnivm::String>("Cloud Services"); });
    type->HookInstanceFunction(env, "synchronize", &synchronizeCloud);
    type->HookInstanceFunction(env, "synchronize", [](jnivm::ENV* e, CloudServices* self, std::shared_ptr<CloudSyncListener> listener) {
        synchronizeCloud(e, self, std::move(listener), JNI_TRUE);
    });
    type->HookInstanceFunction(env, "setExternalDataChangedListener", [](CloudServices* self, std::shared_ptr<CloudExternalDataListener> listener) {
        std::lock_guard<std::mutex> lock(self->mutex);
        self->external_listener = std::move(listener);
    });
    type->HookInstanceFunction(env, "setUserChangedListener", [](CloudServices* self, std::shared_ptr<CloudUserListener> listener) {
        std::lock_guard<std::mutex> lock(self->mutex);
        self->user_listener = std::move(listener);
    });
}
