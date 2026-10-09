#pragma once

class JavaHandler;
class HandlerCallback : public virtual jnivm::Object {};
class HandlerCallbackProxy : public InterfaceProxy, public HandlerCallback {};
class JavaMessage : public jnivm::Object {
public:
    jint what = 0, arg1 = 0, arg2 = 0;
    std::shared_ptr<jnivm::Object> obj;
    std::shared_ptr<JavaHandler> target;
    std::atomic<bool> sent{false};
};
class JavaLooper : public jnivm::Object {
public:
    struct Message {
        std::shared_ptr<JavaHandler> handler;
        std::shared_ptr<Runnable> runnable;
    };
    std::thread::id owner = std::this_thread::get_id();
    std::mutex mutex;
    std::multimap<jlong, Message> messages;
    std::condition_variable changed;
    bool quitting = false;
};
class JavaHandler : public jnivm::Object {
public:
    std::shared_ptr<JavaLooper> looper;
    std::shared_ptr<HandlerCallback> callback;
};
class CallbackRunnable : public Runnable { public: std::function<void()> callback; };
static std::shared_ptr<JavaLooper> main_looper;
static thread_local std::shared_ptr<JavaLooper> thread_looper;
static void prepareJavaLooper(jnivm::ENV* env) {
    if (thread_looper) { javaError(env, "java/lang/RuntimeException", "only one Looper per thread"); return; }
    thread_looper = std::make_shared<JavaLooper>();
    thread_looper->clazz = env->GetClass("android/os/Looper");
}
static void quitJavaLooper(JavaLooper* looper) {
    std::lock_guard<std::mutex> lock(looper->mutex);
    looper->quitting = true;
    looper->messages.clear();
    looper->changed.notify_all();
}
static jlong (*uptimeMillis)() = []() -> jlong {
    timespec value{};
    if (clock_gettime(CLOCK_MONOTONIC, &value)) throw std::runtime_error("clock_gettime failed");
    return value.tv_sec * 1000LL + value.tv_nsec / 1000000;
};

static std::shared_ptr<JavaHandler> newHandler(jnivm::ENV* env, std::shared_ptr<JavaLooper> looper) {
    if (!looper) { javaError(env, "java/lang/RuntimeException", "Handler requires a prepared Looper"); return nullptr; }
    auto handler = std::make_shared<JavaHandler>();
    handler->clazz = env->GetClass("android/os/Handler");
    handler->looper = std::move(looper);
    return handler;
}
static jboolean postAtTime(jnivm::ENV* env, JavaHandler* handler, std::shared_ptr<Runnable> runnable, jlong due) {
    if (!runnable) { javaError(env, "java/lang/NullPointerException", "null Handler callback"); return JNI_FALSE; }
    std::lock_guard<std::mutex> lock(handler->looper->mutex);
    if (handler->looper->quitting) return JNI_FALSE;
    handler->looper->messages.emplace(due, JavaLooper::Message{std::static_pointer_cast<JavaHandler>(handler->shared_from_this()), std::move(runnable)});
    handler->looper->changed.notify_all();
    return JNI_TRUE;
}
static jboolean postDelayed(jnivm::ENV* env, JavaHandler* handler, std::shared_ptr<Runnable> runnable, jlong delay) {
    const jlong now = uptimeMillis();
    const jlong due = delay <= 0 ? now : delay > INT64_MAX - now ? INT64_MAX : now + delay;
    return postAtTime(env, handler, std::move(runnable), due);
}
static void drainJavaLooper(const std::shared_ptr<JavaLooper>& looper) {
    if (!looper || looper->owner != std::this_thread::get_id()) throw std::logic_error("Looper drained from wrong thread");
    for (;;) {
        std::shared_ptr<Runnable> runnable;
        {
            std::lock_guard<std::mutex> lock(looper->mutex);
            auto first = looper->messages.begin();
            if (looper->quitting || first == looper->messages.end() || first->first > uptimeMillis()) return;
            runnable = first->second.runnable;
            looper->messages.erase(first);
        }
        runRunnable(runnable);
    }
}
static void drainMainLooper() { drainJavaLooper(main_looper); }
static jboolean handleJavaMessage(jnivm::ENV* env, HandlerCallback* self, std::shared_ptr<JavaMessage> message) {
    auto arguments = std::make_shared<jnivm::Array<jnivm::Object>>(1);
    (*arguments)[0] = message;
    auto returned = invokeProxy(env, dynamic_cast<InterfaceProxy*>(self), "android/os/Handler$Callback",
        "handleMessage", "(Landroid/os/Message;)Z", arguments);
    if (env->current_exception) return JNI_FALSE;
    if (!returned) { javaError(env, "java/lang/NullPointerException", "null Handler callback result"); return JNI_FALSE; }
    auto jni = env->GetJNIEnv();
    auto type = jni->FindClass("java/lang/Boolean");
    auto object = reinterpret_cast<jobject>(returned.get());
    if (!jni->IsInstanceOf(object, type)) {
        jni->DeleteLocalRef(type);
        javaError(env, "java/lang/ClassCastException", "Handler callback must return Boolean");
        return JNI_FALSE;
    }
    auto value = jni->CallBooleanMethod(object, jni->GetMethodID(type, "booleanValue", "()Z"));
    jni->DeleteLocalRef(type);
    return value;
}
static void registerHandler(jnivm::ENV* env) {
    registerInterfaceProxy<HandlerCallback, HandlerCallbackProxy>(env, "android/os/Handler$Callback", "com/portmaster/runtime/HandlerCallbackProxy");
    auto message = env->GetClass<JavaMessage>("android/os/Message");
    message->Hook(env, "what", &JavaMessage::what);
    message->Hook(env, "arg1", &JavaMessage::arg1);
    message->Hook(env, "arg2", &JavaMessage::arg2);
    message->Hook(env, "obj", &JavaMessage::obj);
    auto obtain = [](jnivm::ENV* e) {
        auto result = std::make_shared<JavaMessage>();
        result->clazz = e->GetClass("android/os/Message");
        return result;
    };
    message->Hook(env, "<init>", +obtain);
    message->Hook(env, "obtain", +obtain);
    env->GetClass("android/os/Handler$Callback")->HookInstanceFunction(env, "handleMessage", &handleJavaMessage);
    auto callback = env->GetClass<CallbackRunnable>("com/portmaster/runtime/CallbackRunnable");
    callback->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Runnable")}; };
    callback->HookInstanceFunction(env, "run", [](CallbackRunnable* self) { self->callback(); });
    auto looper = env->GetClass<JavaLooper>("android/os/Looper");
    prepareJavaLooper(env);
    main_looper = thread_looper;
    looper->Hook(env, "getMainLooper", [] { return main_looper; });
    looper->Hook(env, "myLooper", [] { return thread_looper; });
    looper->Hook(env, "prepare", &prepareJavaLooper);
    looper->HookInstanceFunction(env, "quit", [](jnivm::ENV* e, JavaLooper* self) {
        if (self == main_looper.get()) { javaError(e, "java/lang/RuntimeException", "main Looper cannot quit"); return; }
        quitJavaLooper(self);
    });
    looper->HookInstanceFunction(env, "isCurrentThread", [](JavaLooper* self) -> jboolean { return self->owner == std::this_thread::get_id(); });
    env->GetClass("android/content/Context")->HookInstanceFunction(env, "getMainLooper", [] { return main_looper; });
    auto handler = env->GetClass<JavaHandler>("android/os/Handler");
    handler->Hook(env, "<init>", &newHandler);
    handler->Hook(env, "<init>", [](jnivm::ENV* e, std::shared_ptr<JavaLooper> looper, std::shared_ptr<HandlerCallback> callback) {
        auto result = newHandler(e, std::move(looper));
        if (result) result->callback = std::move(callback);
        return result;
    });
    handler->HookInstanceFunction(env, "dispatchMessage", [](jnivm::ENV* e, JavaHandler* self, std::shared_ptr<JavaMessage> message) {
        if (!message) { javaError(e, "java/lang/NullPointerException", "null Message"); return; }
        if (self->callback && handleJavaMessage(e, self->callback.get(), message)) return;
        // Android's base Handler.handleMessage has no default action.
    });
    handler->Hook(env, "<init>", [](jnivm::ENV* e) { return newHandler(e, thread_looper); });
    handler->HookInstanceFunction(env, "obtainMessage", [](jnivm::ENV* e, JavaHandler* self, jint what) {
        auto result = std::make_shared<JavaMessage>();
        result->clazz = e->GetClass("android/os/Message");
        result->what = what;
        result->target = std::static_pointer_cast<JavaHandler>(self->shared_from_this());
        return result;
    });
    message->HookInstanceFunction(env, "sendToTarget", [](jnivm::ENV* e, JavaMessage* self) {
        if (!self->target) { javaError(e, "java/lang/NullPointerException", "Message has no target"); return; }
        if (self->sent.exchange(true)) { javaError(e, "java/lang/IllegalStateException", "Message already sent"); return; }
        auto message = std::static_pointer_cast<JavaMessage>(self->shared_from_this());
        auto job = std::make_shared<CallbackRunnable>();
        job->clazz = e->GetClass("com/portmaster/runtime/CallbackRunnable");
        job->callback = [message] {
            auto target = message->target;
            if (target->callback) handleJavaMessage(vm->GetEnv().get(), target->callback.get(), message);
        };
        postDelayed(e, self->target.get(), job, 0);
    });
    handler->HookInstanceFunction(env, "getLooper", [](JavaHandler* self) { return self->looper; });
    handler->HookInstanceFunction(env, "post", [](jnivm::ENV* e, JavaHandler* self, std::shared_ptr<Runnable> callback) { return postDelayed(e, self, std::move(callback), 0); });
    handler->HookInstanceFunction(env, "postDelayed", &postDelayed);
    handler->HookInstanceFunction(env, "postAtTime", &postAtTime);
    handler->HookInstanceFunction(env, "removeCallbacks", [](JavaHandler* self, std::shared_ptr<Runnable> callback) {
        std::lock_guard<std::mutex> lock(self->looper->mutex);
        for (auto it = self->looper->messages.begin(); it != self->looper->messages.end();) {
            if (it->second.handler.get() == self && it->second.runnable == callback) it = self->looper->messages.erase(it);
            else ++it;
        }
    });
    handler->HookInstanceFunction(env, "hasCallbacks", [](JavaHandler* self, std::shared_ptr<Runnable> callback) -> jboolean {
        std::lock_guard<std::mutex> lock(self->looper->mutex);
        for (const auto& entry : self->looper->messages)
            if (entry.second.handler.get() == self && entry.second.runnable == callback) return JNI_TRUE;
        return JNI_FALSE;
    });
}
