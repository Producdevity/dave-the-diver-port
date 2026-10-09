#pragma once

static std::vector<std::pair<jlong, jint>> billing_events;
static jobject billing_test_client;
static bool billing_close_on_callback;
static std::thread::id billing_callback_thread;
static jobject billingInvoke(JNIEnv* jni, jclass, jlong handle, jstring name, jobjectArray arguments) {
    auto env = jnivm::ENV::FromJNIEnv(jni);
    auto method = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env, name);
    assert(handle != 601 && method && *method == "onBillingSetupFinished");
    assert(jni->GetArrayLength(arguments) == 1);
    auto result = jni->GetObjectArrayElement(arguments, 0);
    auto type = jni->FindClass("com/android/billingclient/api/BillingResult");
    assert(result && jni->IsInstanceOf(result, type));
    auto helper = jni->FindClass("com/unity3d/player/ReflectionHelper");
    auto reflected = jni->CallStaticObjectMethod(helper,
        jni->GetStaticMethodID(helper, "getMethodID", "(Ljava/lang/Class;Ljava/lang/String;Ljava/lang/String;Z)Ljava/lang/reflect/Method;"),
        type, jni->NewStringUTF("getClass"), jni->NewStringUTF("()Ljava/lang/Object;"), JNI_FALSE);
    assert(reflected && !jni->ExceptionCheck());
    assert(jni->IsSameObject(jni->CallObjectMethod(result, jni->FromReflectedMethod(reflected)), type));
    auto code = jni->CallIntMethod(result, jni->GetMethodID(type, "getResponseCode", "()I"));
    auto text = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env,
        jni->CallObjectMethod(result, jni->GetMethodID(type, "getDebugMessage", "()Ljava/lang/String;")));
    assert(text && (code == 3 ? *text == "Billing service unavailable on device." :
        code == -1 && *text == "Service connection is disconnected."));
    assert(jni->CallIntMethod(result, jni->GetMethodID(type, "getOnPurchasesUpdatedSubResponseCode", "()I")) == 0);
    auto client_type = jni->FindClass("com/android/billingclient/api/BillingClient");
    assert(jni->CallIntMethod(billing_test_client, jni->GetMethodID(client_type, "getConnectionState", "()I")) == (code == 3 ? 0 : 3));
    assert(!jni->CallBooleanMethod(billing_test_client, jni->GetMethodID(client_type, "isReady", "()Z")));
    if (billing_close_on_callback) jni->CallVoidMethod(billing_test_client, jni->GetMethodID(client_type, "endConnection", "()V"));
    billing_events.emplace_back(handle, code);
    billing_callback_thread = std::this_thread::get_id();
    return nullptr;
}

static void testBilling(JNIEnv* jni) {
    assert(jni->PushLocalFrame(96) == JNI_OK);
    auto env = jnivm::ENV::FromJNIEnv(jni);
    auto helper = jni->FindClass("com/unity3d/player/ReflectionHelper");
    auto lookup = jni->GetStaticMethodID(helper, "getMethodID", "(Ljava/lang/Class;Ljava/lang/String;Ljava/lang/String;Z)Ljava/lang/reflect/Method;");
    auto find = [&](jclass type, const char* name, const char* signature, bool is_static = false) {
        auto reflected = jni->CallStaticObjectMethod(helper, lookup, type, jni->NewStringUTF(name), jni->NewStringUTF(signature), static_cast<jboolean>(is_static));
        assert(reflected && !jni->ExceptionCheck());
        return jni->FromReflectedMethod(reflected);
    };
    auto invalid = [&] {
        assert(jni->ExceptionCheck());
        auto error = jni->ExceptionOccurred();
        jni->ExceptionClear();
        assert(jni->IsInstanceOf(error, jni->FindClass("java/lang/IllegalArgumentException")));
    };
    auto manager_type = jni->FindClass("android/content/pm/PackageManager");
    auto query = find(manager_type, "getPackageInfo", "(Ljava/lang/String;I)Ljava/lang/Object;");
    auto package = jni->CallObjectMethod(reinterpret_cast<jobject>(package_manager.get()), query, jni->NewStringUTF("com.mintrocket.drmobile"), 0);
    auto package_type = jni->FindClass("android/content/pm/PackageInfo");
    auto reflected_field = jni->CallStaticObjectMethod(helper,
        jni->GetStaticMethodID(helper, "getFieldID", "(Ljava/lang/Class;Ljava/lang/String;Ljava/lang/String;Z)Ljava/lang/reflect/Field;"),
        package_type, jni->NewStringUTF("firstInstallTime"), jni->NewStringUTF("J"), JNI_FALSE);
    assert(reflected_field && !jni->ExceptionCheck());
    auto install_time = jni->FromReflectedField(reflected_field);
    assert(jni->GetLongField(package, install_time) == 0);
    jni->SetLongField(package, install_time, static_cast<jlong>(1789981500000LL));
    assert(jni->GetLongField(package, install_time) == 1789981500000LL);
    auto second_package = jni->CallObjectMethod(reinterpret_cast<jobject>(package_manager.get()), query, jni->NewStringUTF("com.mintrocket.drmobile"), 0);
    assert(jni->GetLongField(second_package, install_time) == 0);
    auto create = jni->GetStaticMethodID(helper, "newProxyInstance", "(Lcom/unity3d/player/UnityPlayer;JLjava/lang/Class;)Ljava/lang/Object;");
    auto purchase_type = jni->FindClass("com/android/billingclient/api/PurchasesUpdatedListener");
    auto purchase = jni->CallStaticObjectMethod(helper, create, reinterpret_cast<jobject>(player.get()), static_cast<jlong>(601), purchase_type);
    assert(purchase && jni->IsInstanceOf(purchase, purchase_type));
    auto state_type = jni->FindClass("com/android/billingclient/api/BillingClientStateListener");
    auto state = jni->CallStaticObjectMethod(helper, create, reinterpret_cast<jobject>(player.get()), static_cast<jlong>(602), state_type);
    auto replacement = jni->CallStaticObjectMethod(helper, create, reinterpret_cast<jobject>(player.get()), static_cast<jlong>(603), state_type);
    auto pending_type = jni->FindClass("com/android/billingclient/api/PendingPurchasesParams");
    auto pending_builder_type = jni->FindClass("com/android/billingclient/api/PendingPurchasesParams$Builder");
    auto pending_builder = jni->CallStaticObjectMethod(pending_type, find(pending_type, "newBuilder", "()Ljava/lang/Object;", true));
    auto pending_build = find(pending_builder_type, "build", "()Ljava/lang/Object;");
    assert(!jni->CallObjectMethod(pending_builder, pending_build)); invalid();
    assert(jni->IsSameObject(pending_builder, jni->CallObjectMethod(pending_builder,
        find(pending_builder_type, "enableOneTimeProducts", "()Ljava/lang/Object;"))));
    auto pending = jni->CallObjectMethod(pending_builder, pending_build);
    auto pending_object = jnivm::JNITypes<std::shared_ptr<PendingPurchasesParams>>::JNICast(env, pending);
    assert(pending_object && pending_object->one_time && !pending_object->prepaid);
    jni->CallObjectMethod(pending_builder, find(pending_builder_type, "enablePrepaidPlans", "()Ljava/lang/Object;"));
    auto prepaid = jnivm::JNITypes<std::shared_ptr<PendingPurchasesParams>>::JNICast(env, jni->CallObjectMethod(pending_builder, pending_build));
    assert(prepaid->prepaid && !pending_object->prepaid);
    auto type = jni->FindClass("com/android/billingclient/api/BillingClient");
    auto builder_type = jni->FindClass("com/android/billingclient/api/BillingClient$Builder");
    auto create_builder = find(type, "newBuilder", "(Landroid.app.Activity;)Ljava/lang/Object;", true);
    auto build = find(builder_type, "build", "()Ljava/lang/Object;");
    auto empty_context = jni->CallStaticObjectMethod(type, create_builder, nullptr);
    assert(empty_context && !jni->CallObjectMethod(empty_context, build)); invalid();
    auto builder = jni->CallStaticObjectMethod(type, create_builder, reinterpret_cast<jobject>(activity.get()));
    assert(!jni->CallObjectMethod(builder, build)); invalid();
    auto set_listener = find(builder_type, "setListener", "(Lcom.android.billingclient.api.PurchasesUpdatedListener;)Ljava/lang/Object;");
    assert(jni->IsSameObject(builder, jni->CallObjectMethod(builder, set_listener, purchase)));
    assert(!jni->CallObjectMethod(builder, build)); invalid();
    auto set_pending = find(builder_type, "enablePendingPurchases", "(Lcom.android.billingclient.api.PendingPurchasesParams;)Ljava/lang/Object;");
    assert(jni->IsSameObject(builder, jni->CallObjectMethod(builder, set_pending, pending)));
    auto client = jni->CallObjectMethod(builder, build);
    assert(client && !jni->ExceptionCheck());
    assert(jni->IsSameObject(jni->GetObjectClass(client), jni->FindClass("com/android/billingclient/api/BillingClientImpl")));
    assert(jni->IsInstanceOf(client, type));
    billing_test_client = client;
    auto owned = jnivm::JNITypes<std::shared_ptr<BillingClient>>::JNICast(env, client);
    assert(owned->context == activity && owned->pending == pending_object && owned->purchase_listener);
    jni->CallObjectMethod(builder, set_listener, nullptr);
    jni->CallObjectMethod(builder, set_pending, nullptr);
    assert(owned->purchase_listener && owned->pending == pending_object && billing_events.empty());
    assert(!billing_unavailable.load());
    auto start = find(type, "startConnection", "(Lcom.android.billingclient.api.BillingClientStateListener;)V");
    jni->CallVoidMethod(client, start, state);
    assert((billing_events == std::vector<std::pair<jlong, jint>>{{602, 3}}));
    assert(billing_unavailable.load());
    assert(billing_callback_thread == std::this_thread::get_id());
    jni->CallVoidMethod(client, start, replacement);
    assert(billing_events.size() == 2 && billing_events.back().first == 603);
    billing_close_on_callback = true;
    jni->CallVoidMethod(client, start, state);
    billing_close_on_callback = false;
    assert(billing_events.size() == 3 && owned->state == 3 && !owned->state_listener);
    jni->CallVoidMethod(client, start, replacement);
    assert(billing_events.size() == 4 && billing_events.back() == std::make_pair(static_cast<jlong>(603), static_cast<jint>(-1)));
    jni->CallVoidMethod(client, jni->GetMethodID(type, "endConnection", "()V"));
    assert(owned->state == 3 && billing_events.size() == 4 && !jni->ExceptionCheck());
    unity_proxy_lifecycle.finishLaunch();
    jni->CallVoidMethod(client, start, state);
    assert(billing_events.size() == 4 && !jni->ExceptionCheck());
    billing_test_client = nullptr;
    owned.reset(); pending_object.reset(); prepaid.reset();
    jni->PopLocalFrame(nullptr);
    player->jobs.drain();
    puts("PASS billing builder validation, immutable parameters, synchronous unavailable callback, reentrant close, no purchase events, stale player");
}
