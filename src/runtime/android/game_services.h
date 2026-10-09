#pragma once

class ErrorInfo : public jnivm::Object {
public:
    jint code = -1;
    std::shared_ptr<jnivm::String> description;
};
class GamePlayer : public jnivm::Object {};
class PlayerAuthenticationListener : public virtual jnivm::Object {};
class PlayerAuthenticationProxy : public InterfaceProxy, public PlayerAuthenticationListener {};
class GameServices : public EssentialFeature, public AuthenticationListener {
public:
    std::mutex mutex;
    std::shared_ptr<Context> context;
    std::weak_ptr<GoogleAuth> auth;
    std::shared_ptr<PlayerAuthenticationListener> listener;

    void signinFailed(jnivm::ENV* env, std::shared_ptr<jnivm::String> reason) override {
        std::shared_ptr<PlayerAuthenticationListener> current;
        {
            std::lock_guard<std::mutex> lock(mutex);
            current = listener;
        }
        if (!current) return;
        auto error = std::make_shared<ErrorInfo>();
        error->clazz = env->GetClass("com/voxelbusters/essentialkit/utilities/common/ErrorInfo");
        error->code = 0; // GameServices.onSigninFailed uses GameServicesErrorCode.Unknown.
        error->description = std::move(reason);
        auto arguments = std::make_shared<jnivm::Array<jnivm::Object>>(1);
        (*arguments)[0] = error;
        invokeProxy(env, dynamic_cast<InterfaceProxy*>(current.get()),
            "com/voxelbusters/essentialkit/gameservices/IGameServices$IPlayerAuthenticationListener", "onFailure",
            "(Lcom/voxelbusters/essentialkit/utilities/common/ErrorInfo;)V", arguments);
    }
};
static void registerGameServices(jnivm::ENV* env) {
    auto error = env->GetClass<ErrorInfo>("com/voxelbusters/essentialkit/utilities/common/ErrorInfo");
    error->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object")}; };
    error->HookInstanceFunction(env, "getCode", [](ErrorInfo* self) { return self->code; });
    error->HookInstanceFunction(env, "getDescription", [](ErrorInfo* self) { return self->description; });
    error->HookInstanceFunction(env, "toString", [](ErrorInfo* self) {
        return std::make_shared<jnivm::String>("[code=" + std::to_string(self->code) + ", description=" +
            (self->description ? std::string(*self->description) : "null") + "]");
    });
    env->GetClass<GamePlayer>("com/voxelbusters/essentialkit/gameservices/GamePlayer")->baseclasses = error->baseclasses;
    const char* interface = "com/voxelbusters/essentialkit/gameservices/IGameServices$IPlayerAuthenticationListener";
    registerInterfaceProxy<PlayerAuthenticationListener, PlayerAuthenticationProxy>(env, interface, "com/portmaster/runtime/PlayerAuthenticationProxy");
    env->GetClass(interface)->HookInstanceFunction(env, "onFailure", [](jnivm::ENV* e, PlayerAuthenticationListener* self, std::shared_ptr<ErrorInfo> error) {
        auto arguments = std::make_shared<jnivm::Array<jnivm::Object>>(1);
        (*arguments)[0] = error;
        invokeProxy(e, dynamic_cast<InterfaceProxy*>(self), "com/voxelbusters/essentialkit/gameservices/IGameServices$IPlayerAuthenticationListener",
            "onFailure", "(Lcom/voxelbusters/essentialkit/utilities/common/ErrorInfo;)V", arguments);
    });
    env->GetClass(interface)->HookInstanceFunction(env, "onSuccess", [](jnivm::ENV* e, PlayerAuthenticationListener* self, std::shared_ptr<GamePlayer> player) {
        auto arguments = std::make_shared<jnivm::Array<jnivm::Object>>(1);
        (*arguments)[0] = player;
        invokeProxy(e, dynamic_cast<InterfaceProxy*>(self), "com/voxelbusters/essentialkit/gameservices/IGameServices$IPlayerAuthenticationListener",
            "onSuccess", "(Lcom/voxelbusters/essentialkit/gameservices/GamePlayer;)V", arguments);
    });
    auto type = env->GetClass<GameServices>("com/voxelbusters/essentialkit/gameservices/GameServices");
    type->baseclasses = [](jnivm::ENV* e) {
        return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object"),
            e->GetClass("com/voxelbusters/essentialkit/utilities/common/interfaces/IFeature"),
            e->GetClass("com/voxelbusters/essentialkit/socialauth/IAuthenticationListener")};
    };
    type->Hook(env, "<init>", [](jnivm::ENV* e, std::shared_ptr<Context> context) {
        auto result = std::make_shared<GameServices>();
        result->clazz = e->GetClass("com/voxelbusters/essentialkit/gameservices/GameServices");
        result->context = std::move(context);
        return result;
    });
    type->HookInstanceFunction(env, "getFeatureName", [] { return std::make_shared<jnivm::String>("Game Services"); });
    type->HookInstanceFunction(env, "authenticate", [](jnivm::ENV* e, GameServices* self, jboolean interactive, std::shared_ptr<PlayerAuthenticationListener> listener) {
        auto auth = getGoogleAuth(e, self->context);
        {
            std::lock_guard<std::mutex> lock(self->mutex);
            self->listener = std::move(listener);
            self->auth = auth;
        }
        addAuthenticationListener(auth.get(), std::dynamic_pointer_cast<GameServices>(self->shared_from_this()));
        authenticateUnavailable(auth.get(), interactive);
    });
}
