#pragma once

static std::atomic<int> script_calls{0};
static std::vector<jlong> script_finalized, script_errors;
static std::thread::id script_finalize_thread;
static jobject shortcutInvoke(JNIEnv*, jclass, jlong, jstring, jobjectArray);
static jobject cloudInvoke(JNIEnv*, jclass, jlong, jstring, jobjectArray);
static jobject authInvoke(JNIEnv*, jclass, jlong, jstring, jobjectArray);
static jobject billingInvoke(JNIEnv*, jclass, jlong, jstring, jobjectArray);
static jobject cloudSyncInvoke(JNIEnv*, jclass, jlong, jstring, jobjectArray);
static jobject scriptInvoke(JNIEnv* jni, jclass helper, jlong handle, jstring name, jobjectArray arguments) {
    if (handle == 201 || handle == 202) return shortcutInvoke(jni, helper, handle, name, arguments);
    if (handle == 301 || handle == 302) return cloudInvoke(jni, helper, handle, name, arguments);
    if (handle >= 501 && handle <= 503) return authInvoke(jni, helper, handle, name, arguments);
    if (handle >= 601 && handle <= 603) return billingInvoke(jni, helper, handle, name, arguments);
    if (handle >= 701 && handle <= 703) return cloudSyncInvoke(jni, helper, handle, name, arguments);
    auto text = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(jnivm::ENV::FromJNIEnv(jni), name);
    assert(text && *text == "run" && !arguments);
    ++script_calls;
    if (handle == 102) {
        javaError(jnivm::ENV::FromJNIEnv(jni), "java/lang/IllegalStateException", "callback fixture");
        return nullptr;
    }
    if (handle == 101) return jni->CallStaticObjectMethod(helper,
        jni->GetStaticMethodID(helper, "createInvocationError", "(JZ)Ljava/lang/Object;"), static_cast<jlong>(401), JNI_TRUE);
    return nullptr;
}
static void scriptFinalize(JNIEnv*, jclass, jlong handle) {
    script_finalized.push_back(handle);
    script_finalize_thread = std::this_thread::get_id();
}
static void scriptLogError(JNIEnv*, jclass, jlong handle) { script_errors.push_back(handle); }

static void testScriptProxy(JNIEnv* jni) {
    auto helper = jni->FindClass("com/unity3d/player/ReflectionHelper");
    JNINativeMethod methods[] = {
        {const_cast<char*>("nativeProxyInvoke"), const_cast<char*>("(JLjava/lang/String;[Ljava/lang/Object;)Ljava/lang/Object;"), reinterpret_cast<void*>(&scriptInvoke)},
        {const_cast<char*>("nativeProxyFinalize"), const_cast<char*>("(J)V"), reinterpret_cast<void*>(&scriptFinalize)},
        {const_cast<char*>("nativeProxyLogJNIInvokeException"), const_cast<char*>("(J)V"), reinterpret_cast<void*>(&scriptLogError)},
    };
    assert(jni->RegisterNatives(helper, methods, 3) == JNI_OK);
    player->jobs.bind();
    auto create = jni->GetStaticMethodID(helper, "newProxyInstance", "(Lcom/unity3d/player/UnityPlayer;JLjava/lang/Class;)Ljava/lang/Object;");
    auto create_many = jni->GetStaticMethodID(helper, "newProxyInstance", "(Lcom/unity3d/player/UnityPlayer;J[Ljava/lang/Class;)Ljava/lang/Object;");
    auto runnable = jni->FindClass("java/lang/Runnable");
    auto run = jni->GetMethodID(runnable, "run", "()V");
    for (jlong handle : {100, 101, 102}) {
        assert(jni->PushLocalFrame(16) == JNI_OK);
        auto proxy = jni->CallStaticObjectMethod(helper, create, reinterpret_cast<jobject>(player.get()), handle, runnable);
        assert(proxy && !jni->ExceptionCheck() && jni->IsInstanceOf(proxy, runnable));
        jni->CallVoidMethod(proxy, run);
        if (handle == 102) {
            assert(jni->ExceptionCheck());
            jni->ExceptionClear();
        } else assert(!jni->ExceptionCheck());
        if (handle == 100) {
            auto retained = jni->NewGlobalRef(proxy);
            std::thread caller([&] {
                JNIEnv* worker = nullptr;
                assert(vm->GetJavaVM()->AttachCurrentThread(&worker, nullptr) == JNI_OK);
                worker->CallVoidMethod(retained, run);
                assert(!worker->ExceptionCheck());
                vm->GetJavaVM()->DetachCurrentThread();
            });
            caller.join();
            jni->DeleteGlobalRef(retained);
        }
        jni->PopLocalFrame(nullptr);
        assert(script_finalized.size() == static_cast<size_t>(handle - 100));
        player->jobs.drain();
        assert(script_finalized.back() == handle && script_finalize_thread == std::this_thread::get_id());
    }
    assert(script_calls == 4 && script_errors == std::vector<jlong>{401});
    assert(jni->PushLocalFrame(16) == JNI_OK);
    auto interfaces = jni->NewObjectArray(1, jni->FindClass("java/lang/Class"), runnable);
    auto stale = jni->CallStaticObjectMethod(helper, create_many, reinterpret_cast<jobject>(player.get()), static_cast<jlong>(103), interfaces);
    assert(stale && !jni->ExceptionCheck());
    unity_proxy_lifecycle.finishLaunch();
    jni->CallVoidMethod(stale, run);
    assert(script_calls == 4 && !jni->ExceptionCheck());
    jni->PopLocalFrame(nullptr);
    player->jobs.drain();
    assert(script_finalized.size() == 3);
    assert(!jni->CallStaticObjectMethod(helper, create, reinterpret_cast<jobject>(player.get()), static_cast<jlong>(104), nullptr));
    assert(jni->ExceptionCheck());
    jni->ExceptionClear();
}
