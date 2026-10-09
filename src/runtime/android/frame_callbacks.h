#pragma once

class JavaThread : public jnivm::Object {
public:
    virtual void start(jnivm::ENV*) = 0;
};
class JavaHandlerThread : public JavaThread {
public:
    std::string name;
    std::mutex mutex;
    std::condition_variable ready;
    std::shared_ptr<JavaLooper> looper;
    std::thread worker;
    bool started = false, finished = false;
    void start(jnivm::ENV* env) override {
        std::lock_guard<std::mutex> lock(mutex);
        if (started) { javaError(env, "java/lang/IllegalThreadStateException", "thread already started"); return; }
        started = true;
        worker = std::thread([this] {
            JNIEnv* jni = nullptr;
            if (vm->GetJavaVM()->AttachCurrentThread(&jni, nullptr) != JNI_OK) _exit(92);
            pthread_setname_np(pthread_self(), name.substr(0, 15).c_str());
            prepareJavaLooper(vm->GetEnv().get());
            {
                std::lock_guard<std::mutex> lock(mutex);
                looper = thread_looper;
                ready.notify_all();
            }
            for (;;) {
                drainJavaLooper(thread_looper);
                std::unique_lock<std::mutex> lock(thread_looper->mutex);
                if (thread_looper->quitting) break;
                if (thread_looper->messages.empty()) thread_looper->changed.wait(lock);
                else {
                    const auto remaining = thread_looper->messages.begin()->first - uptimeMillis();
                    if (remaining > 0) thread_looper->changed.wait_for(lock, std::chrono::milliseconds(remaining));
                }
            }
            thread_looper.reset();
            vm->GetJavaVM()->DetachCurrentThread();
            std::lock_guard<std::mutex> lock(mutex);
            finished = true;
            ready.notify_all();
        });
    }
    std::shared_ptr<JavaLooper> getLooper() {
        std::unique_lock<std::mutex> lock(mutex);
        if (!started) return nullptr;
        ready.wait(lock, [&] { return looper || finished; });
        return finished ? nullptr : looper;
    }
};
static std::mutex handler_threads_mutex;
static std::vector<std::shared_ptr<JavaHandlerThread>> handler_threads;
static void stopHandlerThreads() {
    std::vector<std::shared_ptr<JavaHandlerThread>> threads;
    { std::lock_guard<std::mutex> lock(handler_threads_mutex); threads.swap(handler_threads); }
    for (auto& thread : threads) if (auto looper = thread->getLooper()) quitJavaLooper(looper.get());
    for (auto& thread : threads) if (thread->worker.joinable()) thread->worker.join();
}

class FrameCallback : public virtual jnivm::Object {};
class FrameCallbackProxy : public InterfaceProxy, public FrameCallback {};
class FrameHandlerProxy : public InterfaceProxy, public FrameCallback, public HandlerCallback {};
struct FrameTicket {
    std::shared_ptr<FrameCallback> callback;
    std::atomic<bool> active{true};
};
class JavaChoreographer : public jnivm::Object {
public:
    std::shared_ptr<JavaHandler> handler;
    std::mutex mutex;
    std::vector<std::shared_ptr<FrameTicket>> pending;
};
static thread_local std::shared_ptr<JavaChoreographer> thread_choreographer;
static jlong (*frameTimeNanos)() = []() -> jlong {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
};
static void doJavaFrame(jnivm::ENV* env, FrameCallback* self, jlong timestamp) {
    auto arguments = std::make_shared<jnivm::Array<jnivm::Object>>(1);
    (*arguments)[0] = boxed<Long>(env, "java/lang/Long", timestamp);
    invokeProxy(env, dynamic_cast<InterfaceProxy*>(self), "android/view/Choreographer$FrameCallback", "doFrame", "(J)V", arguments);
}
static void registerFrameCallbacks(jnivm::ENV* env) {
    auto base = env->GetClass<JavaThread>("java/lang/Thread");
    base->HookInstanceFunction(env, "start", [](jnivm::ENV* e, JavaThread* self) { self->start(e); });
    auto thread = env->GetClass<JavaHandlerThread>("android/os/HandlerThread");
    thread->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Thread")}; };
    thread->Hook(env, "<init>", [](jnivm::ENV* e, std::shared_ptr<jnivm::String> name) -> std::shared_ptr<JavaHandlerThread> {
        if (!name) { javaError(e, "java/lang/NullPointerException", "null thread name"); return nullptr; }
        auto result = std::make_shared<JavaHandlerThread>();
        result->clazz = e->GetClass("android/os/HandlerThread");
        result->name = *name;
        std::lock_guard<std::mutex> lock(handler_threads_mutex);
        handler_threads.push_back(result);
        return result;
    });
    thread->HookInstanceFunction(env, "getLooper", [](JavaHandlerThread* self) { return self->getLooper(); });
    thread->HookInstanceFunction(env, "quit", [](JavaHandlerThread* self) -> jboolean {
        auto looper = self->getLooper();
        if (!looper) return JNI_FALSE;
        quitJavaLooper(looper.get());
        return JNI_TRUE;
    });
    registerInterfaceProxy<FrameCallback, FrameCallbackProxy>(env, "android/view/Choreographer$FrameCallback", "com/portmaster/runtime/FrameCallbackProxy");
    env->GetClass("android/view/Choreographer$FrameCallback")->HookInstanceFunction(env, "doFrame", &doJavaFrame);
    env->GetClass<FrameHandlerProxy>("com/portmaster/runtime/FrameHandlerProxy")->baseclasses = [](jnivm::ENV* e) {
        return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/reflect/Proxy"), e->GetClass("android/os/Handler$Callback"), e->GetClass("android/view/Choreographer$FrameCallback")};
    };
    auto type = env->GetClass<JavaChoreographer>("android/view/Choreographer");
    type->Hook(env, "getInstance", [](jnivm::ENV* e) -> std::shared_ptr<JavaChoreographer> {
        if (!thread_looper) { javaError(e, "java/lang/IllegalStateException", "Choreographer requires a Looper"); return nullptr; }
        auto instance = thread_choreographer;
        if (!instance) {
            instance = std::make_shared<JavaChoreographer>();
            instance->clazz = e->GetClass("android/view/Choreographer");
            instance->handler = newHandler(e, thread_looper);
            thread_choreographer = instance;
        }
        return instance;
    });
    type->HookInstanceFunction(env, "postFrameCallback", [](jnivm::ENV* e, JavaChoreographer* self, std::shared_ptr<FrameCallback> callback) {
        if (!callback) { javaError(e, "java/lang/NullPointerException", "null frame callback"); return; }
        const auto refresh = display_backend().current.refresh_rate;
        if (!(refresh > 0)) { javaError(e, "java/lang/IllegalStateException", "display refresh unavailable"); return; }
        auto ticket = std::make_shared<FrameTicket>();
        ticket->callback = std::move(callback);
        { std::lock_guard<std::mutex> lock(self->mutex); self->pending.push_back(ticket); }
        std::weak_ptr<JavaChoreographer> owner = std::static_pointer_cast<JavaChoreographer>(self->shared_from_this());
        auto job = std::make_shared<CallbackRunnable>();
        job->clazz = e->GetClass("com/portmaster/runtime/CallbackRunnable");
        job->callback = [owner, ticket] {
            auto current = owner.lock();
            if (!current) return;
            {
                std::lock_guard<std::mutex> lock(current->mutex);
                auto found = std::find(current->pending.begin(), current->pending.end(), ticket);
                if (found != current->pending.end()) current->pending.erase(found);
            }
            if (ticket->active.exchange(false)) doJavaFrame(vm->GetEnv().get(), ticket->callback.get(), frameTimeNanos());
        };
        // Timer fallback at the firmware display rate; timestamp is actual callback time.
        const jlong period = static_cast<jlong>(1000000000.0 / refresh);
        const jlong now = frameTimeNanos();
        const jlong delay = (period - now % period + 999999) / 1000000;
        if (!postDelayed(e, self->handler.get(), job, delay)) {
            ticket->active = false;
            std::lock_guard<std::mutex> lock(self->mutex);
            self->pending.erase(std::find(self->pending.begin(), self->pending.end(), ticket));
        }
    });
    type->HookInstanceFunction(env, "removeFrameCallback", [](JavaChoreographer* self, std::shared_ptr<FrameCallback> callback) {
        std::lock_guard<std::mutex> lock(self->mutex);
        for (const auto& ticket : self->pending) if (ticket->callback == callback) ticket->active = false;
    });
}
