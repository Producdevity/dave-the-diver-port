#pragma once

class AuthenticationListener : public virtual jnivm::Object {
public:
    virtual void signinFailed(jnivm::ENV*, std::shared_ptr<jnivm::String>) = 0;
};
class GoogleAuth : public jnivm::Object {
public:
    std::shared_ptr<Context> context;
    std::mutex mutex;
    std::vector<std::shared_ptr<AuthenticationListener>> listeners;
};
static std::mutex google_auth_mutex;
static std::shared_ptr<GoogleAuth> google_auth;

static std::shared_ptr<GoogleAuth> getGoogleAuth(jnivm::ENV* env, std::shared_ptr<Context> context) {
    std::lock_guard<std::mutex> lock(google_auth_mutex);
    if (!google_auth) {
        google_auth = std::make_shared<GoogleAuth>();
        google_auth->clazz = env->GetClass("com/voxelbusters/essentialkit/socialauth/GoogleAuth");
        google_auth->context = std::move(context);
    }
    return google_auth;
}
static void addAuthenticationListener(GoogleAuth* self, std::shared_ptr<AuthenticationListener> listener) {
    std::lock_guard<std::mutex> lock(self->mutex);
    if (std::find(self->listeners.begin(), self->listeners.end(), listener) == self->listeners.end())
        self->listeners.push_back(std::move(listener));
}
static void authenticateUnavailable(GoogleAuth* self, jboolean) {
    auto auth = std::static_pointer_cast<GoogleAuth>(self->shared_from_this());
    ui_jobs.post([auth] {
        std::vector<std::shared_ptr<AuthenticationListener>> listeners;
        {
            std::lock_guard<std::mutex> lock(auth->mutex);
            listeners = auth->listeners;
        }
        auto env = vm->GetEnv();
        auto reason = std::make_shared<jnivm::String>("Google Play Games services are unavailable on this platform.");
        std::fprintf(stderr, "GoogleAuth: optional Play Games unavailable; notifying %zu subscribers\n", listeners.size());
        for (const auto& listener : listeners) {
            if (!listener) { javaError(env.get(), "java/lang/NullPointerException", "null authentication listener"); break; }
            listener->signinFailed(env.get(), reason);
            if (env->current_exception) break;
        }
    });
}
static void registerSocialAuth(jnivm::ENV* env) {
    auto listener = env->GetClass<AuthenticationListener>("com/voxelbusters/essentialkit/socialauth/IAuthenticationListener");
    listener->HookInstanceFunction(env, "onSigninFailed", [](jnivm::ENV* e, AuthenticationListener* self, std::shared_ptr<jnivm::String> reason) {
        self->signinFailed(e, std::move(reason));
    });
    auto type = env->GetClass<GoogleAuth>("com/voxelbusters/essentialkit/socialauth/GoogleAuth");
    type->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object")}; };
    type->Hook(env, "getInstance", &getGoogleAuth);
    type->HookInstanceFunction(env, "AddListener", &addAuthenticationListener);
    type->HookInstanceFunction(env, "Authenticate", &authenticateUnavailable);
    type->HookInstanceFunction(env, "isSignedIn", []() -> jboolean { return JNI_FALSE; });
    type->HookInstanceFunction(env, "getPlayerId", []() -> std::shared_ptr<jnivm::String> { return nullptr; });
    type->HookInstanceFunction(env, "RemoveListener", [](GoogleAuth* self, std::shared_ptr<AuthenticationListener> listener) {
        std::lock_guard<std::mutex> lock(self->mutex);
        auto found = std::find(self->listeners.begin(), self->listeners.end(), listener);
        if (found != self->listeners.end()) self->listeners.erase(found);
    });
}
