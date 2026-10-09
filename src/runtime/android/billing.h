#pragma once

static std::atomic<bool> billing_unavailable{false};

class PurchasesUpdatedListener : public virtual jnivm::Object {};
class PurchasesUpdatedProxy : public InterfaceProxy, public PurchasesUpdatedListener {};
class BillingStateListener : public virtual jnivm::Object {};
class BillingStateProxy : public InterfaceProxy, public BillingStateListener {};
class BillingResult : public jnivm::Object {
public:
    jint response_code = 3;
    std::shared_ptr<jnivm::String> message;
};
class PendingPurchasesParams : public jnivm::Object {
public:
    bool one_time = false, prepaid = false;
};
class PendingPurchasesBuilder : public jnivm::Object {
public:
    bool one_time = false, prepaid = false;
};
class BillingClientBuilder : public jnivm::Object {
public:
    std::shared_ptr<Context> context;
    std::shared_ptr<PurchasesUpdatedListener> listener;
    std::shared_ptr<PendingPurchasesParams> pending;
};
class BillingClient : public jnivm::Object {
public:
    std::mutex mutex;
    jint state = 0;
    std::shared_ptr<Context> context;
    std::shared_ptr<PurchasesUpdatedListener> purchase_listener;
    std::shared_ptr<PendingPurchasesParams> pending;
    std::shared_ptr<BillingStateListener> state_listener;
};
class BillingClientImpl : public BillingClient {};

static void registerBilling(jnivm::ENV* env) {
    const char* purchases = "com/android/billingclient/api/PurchasesUpdatedListener";
    const char* state = "com/android/billingclient/api/BillingClientStateListener";
    registerInterfaceProxy<PurchasesUpdatedListener, PurchasesUpdatedProxy>(env, purchases, "com/portmaster/runtime/PurchasesUpdatedProxy");
    registerInterfaceProxy<BillingStateListener, BillingStateProxy>(env, state, "com/portmaster/runtime/BillingStateProxy");
    auto object_base = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object")}; };
    auto result_type = env->GetClass<BillingResult>("com/android/billingclient/api/BillingResult");
    result_type->baseclasses = object_base;
    result_type->HookInstanceFunction(env, "getResponseCode", [](BillingResult* self) { return self->response_code; });
    result_type->HookInstanceFunction(env, "getDebugMessage", [](BillingResult* self) { return self->message; });
    result_type->HookInstanceFunction(env, "getOnPurchasesUpdatedSubResponseCode", []() -> jint { return 0; });
    env->GetClass(state)->HookInstanceFunction(env, "onBillingSetupFinished", [](jnivm::ENV* e, BillingStateListener* self, std::shared_ptr<BillingResult> result) {
        auto arguments = std::make_shared<jnivm::Array<jnivm::Object>>(1);
        (*arguments)[0] = result;
        invokeProxy(e, dynamic_cast<InterfaceProxy*>(self), "com/android/billingclient/api/BillingClientStateListener",
            "onBillingSetupFinished", "(Lcom/android/billingclient/api/BillingResult;)V", arguments);
    });
    env->GetClass(state)->HookInstanceFunction(env, "onBillingServiceDisconnected", [](jnivm::ENV* e, BillingStateListener* self) {
        invokeProxy(e, dynamic_cast<InterfaceProxy*>(self), "com/android/billingclient/api/BillingClientStateListener",
            "onBillingServiceDisconnected", "()V", nullptr);
    });
    auto pending_type = env->GetClass<PendingPurchasesParams>("com/android/billingclient/api/PendingPurchasesParams");
    auto pending_builder = env->GetClass<PendingPurchasesBuilder>("com/android/billingclient/api/PendingPurchasesParams$Builder");
    pending_type->baseclasses = pending_builder->baseclasses = object_base;
    pending_type->Hook(env, "newBuilder", [](jnivm::ENV* e) {
        auto result = std::make_shared<PendingPurchasesBuilder>();
        result->clazz = e->GetClass("com/android/billingclient/api/PendingPurchasesParams$Builder");
        return result;
    });
    pending_builder->HookInstanceFunction(env, "enableOneTimeProducts", [](PendingPurchasesBuilder* self) {
        self->one_time = true;
        return std::static_pointer_cast<PendingPurchasesBuilder>(self->shared_from_this());
    });
    pending_builder->HookInstanceFunction(env, "enablePrepaidPlans", [](PendingPurchasesBuilder* self) {
        self->prepaid = true;
        return std::static_pointer_cast<PendingPurchasesBuilder>(self->shared_from_this());
    });
    pending_builder->HookInstanceFunction(env, "build", [](jnivm::ENV* e, PendingPurchasesBuilder* self) -> std::shared_ptr<PendingPurchasesParams> {
        if (!self->one_time) {
            javaError(e, "java/lang/IllegalArgumentException", "Pending purchases for one-time products must be supported.");
            return nullptr;
        }
        auto result = std::make_shared<PendingPurchasesParams>();
        result->clazz = e->GetClass("com/android/billingclient/api/PendingPurchasesParams");
        result->one_time = self->one_time;
        result->prepaid = self->prepaid;
        return result;
    });
    auto client = env->GetClass<BillingClient>("com/android/billingclient/api/BillingClient");
    env->GetClass<BillingClientImpl>("com/android/billingclient/api/BillingClientImpl")->baseclasses = [](jnivm::ENV* e) {
        return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("com/android/billingclient/api/BillingClient")};
    };
    auto builder = env->GetClass<BillingClientBuilder>("com/android/billingclient/api/BillingClient$Builder");
    client->baseclasses = builder->baseclasses = object_base;
    client->Hook(env, "newBuilder", [](jnivm::ENV* e, std::shared_ptr<Context> context) {
        auto result = std::make_shared<BillingClientBuilder>();
        result->clazz = e->GetClass("com/android/billingclient/api/BillingClient$Builder");
        result->context = std::move(context);
        return result;
    });
    builder->HookInstanceFunction(env, "setListener", [](BillingClientBuilder* self, std::shared_ptr<PurchasesUpdatedListener> listener) {
        self->listener = std::move(listener);
        return std::static_pointer_cast<BillingClientBuilder>(self->shared_from_this());
    });
    builder->HookInstanceFunction(env, "enablePendingPurchases", [](BillingClientBuilder* self, std::shared_ptr<PendingPurchasesParams> pending) {
        self->pending = std::move(pending);
        return std::static_pointer_cast<BillingClientBuilder>(self->shared_from_this());
    });
    builder->HookInstanceFunction(env, "build", [](jnivm::ENV* e, BillingClientBuilder* self) -> std::shared_ptr<BillingClient> {
        if (!self->context) { javaError(e, "java/lang/IllegalArgumentException", "Please provide a valid Context."); return nullptr; }
        if (!self->listener) { javaError(e, "java/lang/IllegalArgumentException", "Please provide a valid listener for purchases updates."); return nullptr; }
        if (!self->pending || !self->pending->one_time) {
            javaError(e, "java/lang/IllegalArgumentException", "Pending purchases for one-time products must be supported.");
            return nullptr;
        }
        auto result = std::make_shared<BillingClientImpl>();
        result->clazz = e->GetClass("com/android/billingclient/api/BillingClientImpl");
        result->context = self->context;
        result->purchase_listener = self->listener;
        result->pending = self->pending;
        return result;
    });
    client->HookInstanceFunction(env, "getConnectionState", [](BillingClient* self) {
        std::lock_guard<std::mutex> lock(self->mutex);
        return self->state;
    });
    client->HookInstanceFunction(env, "isReady", []() -> jboolean { return JNI_FALSE; });
    client->HookInstanceFunction(env, "startConnection", [](jnivm::ENV* e, BillingClient* self, std::shared_ptr<BillingStateListener> listener) {
        if (!listener) { javaError(e, "java/lang/NullPointerException", "null billing state listener"); return; }
        bool closed;
        {
            std::lock_guard<std::mutex> lock(self->mutex);
            closed = self->state == 3;
            if (!closed) self->state_listener = listener;
        }
        auto result = std::make_shared<BillingResult>();
        result->clazz = e->GetClass("com/android/billingclient/api/BillingResult");
        result->response_code = closed ? -1 : 3;
        if (!closed) billing_unavailable.store(true);
        result->message = std::make_shared<jnivm::String>(closed ? "Service connection is disconnected." : "Billing service unavailable on device.");
        auto arguments = std::make_shared<jnivm::Array<jnivm::Object>>(1);
        (*arguments)[0] = result;
        std::fprintf(stderr, "BillingClient: missing Android store, setup result=%d state=%d\n", result->response_code, closed ? 3 : 0);
        // BillingClientImpl reports an absent Play Store directly, outside its state lock.
        invokeProxy(e, dynamic_cast<InterfaceProxy*>(listener.get()), "com/android/billingclient/api/BillingClientStateListener",
            "onBillingSetupFinished", "(Lcom/android/billingclient/api/BillingResult;)V", arguments);
    });
    client->HookInstanceFunction(env, "endConnection", [](BillingClient* self) {
        std::lock_guard<std::mutex> lock(self->mutex);
        self->state = 3;
        self->state_listener.reset();
    });
}
