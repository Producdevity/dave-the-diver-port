#pragma once

class ProxyInvocationError : public jnivm::Object {
public:
    jlong handle = 0;
    jboolean default_method = JNI_FALSE;
};
struct ScriptProxyCall {
    bool active;
    explicit ScriptProxyCall(uint64_t generation) : active(unity_proxy_lifecycle.begin(generation)) {}
    ~ScriptProxyCall() { if (active && !unity_proxy_lifecycle.end()) std::abort(); }
};

InterfaceProxy::~InterfaceProxy() {
    if (!unity_owner) return;
    // Reference release can hold VM locks; run native finalization after it returns.
    unity_owner->jobs.post([generation = unity_generation, handle = delegate] {
        ScriptProxyCall call(generation);
        if (!call.active) return;
        auto env = vm->GetEnv();
        using Finalize = void (*)(JNIEnv*, jclass, jlong);
        auto type = env->GetClass("com/unity3d/player/ReflectionHelper");
        registeredNative<Finalize>("com/unity3d/player/ReflectionHelper", "nativeProxyFinalize", "(J)V")(
            env->GetJNIEnv(), reinterpret_cast<jclass>(type.get()), handle);
    });
}

static std::shared_ptr<jnivm::Object> invokeScriptProxy(jnivm::ENV* env, InterfaceProxy* proxy, const char* name,
                              const std::shared_ptr<jnivm::Array<jnivm::Object>>& args) {
    ScriptProxyCall call(proxy->unity_generation);
    if (!call.active) {
        std::fprintf(stderr, "Unity scripting proxy ignored after player unload\n");
        return nullptr;
    }
    auto jni = env->GetJNIEnv();
    if (jni->PushLocalFrame(8)) _exit(91);
    auto type = reinterpret_cast<jclass>(env->GetClass("com/unity3d/player/ReflectionHelper").get());
    auto method = jni->NewStringUTF(name);
    auto parameters = jnivm::JNITypes<std::shared_ptr<jnivm::Array<jnivm::Object>>>::ToJNIType(env, args);
    using Invoke = jobject (*)(JNIEnv*, jclass, jlong, jstring, jobjectArray);
    auto result = registeredNative<Invoke>("com/unity3d/player/ReflectionHelper", "nativeProxyInvoke", "(JLjava/lang/String;[Ljava/lang/Object;)Ljava/lang/Object;")(
        jni, type, proxy->delegate, method, reinterpret_cast<jobjectArray>(parameters));
    std::shared_ptr<jnivm::Object> returned;
    if (!jni->ExceptionCheck()) {
        auto object = jnivm::JNITypes<std::shared_ptr<jnivm::Object>>::JNICast(env, result);
        if (auto error = std::dynamic_pointer_cast<ProxyInvocationError>(object)) {
            // These interfaces have no Java default implementation.
            using Log = void (*)(JNIEnv*, jclass, jlong);
            registeredNative<Log>("com/unity3d/player/ReflectionHelper", "nativeProxyLogJNIInvokeException", "(J)V")(
                jni, type, error->handle);
        } else returned = std::move(object);
    }
    jni->PopLocalFrame(nullptr);
    return returned;
}

using InterfaceProxyFactory = std::function<std::shared_ptr<jnivm::Object>(jnivm::ENV*, jlong, std::shared_ptr<jnivm::Array<jnivm::Class>>)>;
static void registerScriptProxies(jnivm::ENV* env, InterfaceProxyFactory factory) {
    auto helper = env->GetClass("com/unity3d/player/ReflectionHelper");
    env->GetClass<ProxyInvocationError>("com/unity3d/player/C0081q");
    helper->Hook(env, "createInvocationError", [](jlong handle, jboolean use_default) -> std::shared_ptr<jnivm::Object> {
        auto result = std::make_shared<ProxyInvocationError>();
        result->clazz = vm->GetEnv()->GetClass("com/unity3d/player/C0081q");
        result->handle = handle;
        result->default_method = use_default;
        return result;
    });
    auto create = [factory](jnivm::ENV* e, std::shared_ptr<UnityPlayer> owner, jlong handle,
                            std::shared_ptr<jnivm::Array<jnivm::Class>> types) -> std::shared_ptr<jnivm::Object> {
        if (!owner || !types) { javaError(e, "java/lang/NullPointerException", "null scripting proxy argument"); return nullptr; }
        auto object = factory(e, handle, types);
        auto proxy = std::dynamic_pointer_cast<InterfaceProxy>(object);
        if (!proxy) _exit(91);
        proxy->unity_owner = std::move(owner);
        proxy->unity_generation = unity_proxy_lifecycle.current();
        return object;
    };
    helper->Hook(env, "newProxyInstance", [create](jnivm::ENV* e, std::shared_ptr<UnityPlayer> owner, jlong handle,
                                                  std::shared_ptr<jnivm::Class> type) -> std::shared_ptr<jnivm::Object> {
        if (!type) { javaError(e, "java/lang/NullPointerException", "null proxy interface"); return nullptr; }
        auto types = std::make_shared<jnivm::Array<jnivm::Class>>(1);
        (*types)[0] = type;
        return create(e, std::move(owner), handle, types);
    });
    helper->Hook(env, "newProxyInstance", std::move(create));
}
