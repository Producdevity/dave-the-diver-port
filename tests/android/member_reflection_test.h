#pragma once

static void testMemberReflection(JNIEnv* jni) {
    auto env = vm->GetEnv();
    auto owner = env->GetClass("fixture/Constructed");
    owner->HookInstanceFunction(env.get(), "value", [](ConstructorFixture* self) -> jint { return self->value; });
    owner->HookInstanceFunction(env.get(), "pick", [](std::shared_ptr<Context>) -> jint { return 3; });
    owner->HookInstanceFunction(env.get(), "pick", [](std::shared_ptr<Activity>) -> jint { return 4; });
    owner->Hook(env.get(), "staticValue", []() -> jint { return 42; });
    owner->HookInstanceProperty(env.get(), "number", &ConstructorFixture::value);
    owner->HookGetterFunction(env.get(), "STATIC_NUMBER", []() -> jint { return 91; });
    auto cl = reinterpret_cast<jclass>(owner.get());
    auto child = reinterpret_cast<jclass>(env->GetClass("fixture/Child").get());
    auto helper = jni->FindClass("com/unity3d/player/ReflectionHelper");
    auto method_lookup = jni->GetStaticMethodID(helper, "getMethodID", "(Ljava/lang/Class;Ljava/lang/String;Ljava/lang/String;Z)Ljava/lang/reflect/Method;");
    auto field_lookup = jni->GetStaticMethodID(helper, "getFieldID", "(Ljava/lang/Class;Ljava/lang/String;Ljava/lang/String;Z)Ljava/lang/reflect/Field;");
    auto find = [&](jmethodID lookup, jclass type, const char* name, const char* signature, bool is_static = false) {
        return jni->CallStaticObjectMethod(helper, lookup, type, jni->NewStringUTF(name), jni->NewStringUTF(signature), static_cast<jboolean>(is_static));
    };
    auto unity = jni->FindClass("com/unity3d/player/UnityPlayer");
    auto current_activity = jni->FromReflectedField(find(field_lookup, unity, "currentActivity", "Ljava/lang/Object;", true));
    auto current_context = jni->GetStaticFieldID(unity, "currentContext", "Landroid/content/Context;");
    auto actual_activity = reinterpret_cast<jobject>(activity.get());
    auto system = jni->FindClass("java/lang/System");
    auto identity_hash = jni->FromReflectedMethod(find(method_lookup, system, "identityHashCode", "(Ljava/lang/Object;)I", true));
    assert(identity_hash && jni->CallStaticIntMethod(system, identity_hash, nullptr) == 0);
    auto hash = jni->CallStaticIntMethod(system, identity_hash, actual_activity);
    auto retained_activity = jni->NewGlobalRef(actual_activity);
    auto object_hash = jni->GetMethodID(jni->FindClass("java/lang/Object"), "hashCode", "()I");
    assert(hash == jni->CallIntMethod(actual_activity, object_hash));
    assert(hash == jni->CallStaticIntMethod(system, identity_hash, retained_activity));
    jni->DeleteGlobalRef(retained_activity);
    assert(current_activity && jni->IsSameObject(jni->GetStaticObjectField(unity, current_activity), actual_activity));
    assert(jni->IsSameObject(jni->GetStaticObjectField(unity, current_context), actual_activity));
    auto activity_type = jni->GetObjectClass(actual_activity);
    auto inherited_get_class = jni->FromReflectedMethod(find(method_lookup, activity_type, "getClass", "()Ljava/lang/Object;"));
    assert(inherited_get_class && jni->IsSameObject(jni->CallObjectMethod(actual_activity, inherited_get_class), activity_type));
    auto class_type = jni->FindClass("java/lang/Class");
    auto is_array_reflected = find(method_lookup, class_type, "isArray", "()Z");
    assert(is_array_reflected && !jni->ExceptionCheck());
    auto is_array = jni->FromReflectedMethod(is_array_reflected);
    assert(!jni->CallBooleanMethod(activity_type, is_array));
    assert(!jni->CallBooleanMethod(jni->FindClass("java/lang/String"), is_array));
    auto ints = jni->NewIntArray(0);
    auto bytes = jni->NewByteArray(2);
    auto strings = jni->NewObjectArray(1, jni->FindClass("java/lang/String"), jni->NewStringUTF("value"));
    auto nested = jni->NewObjectArray(0, jni->GetObjectClass(ints), nullptr);
    for (jobject array : {static_cast<jobject>(ints), static_cast<jobject>(bytes), static_cast<jobject>(strings), static_cast<jobject>(nested)})
        assert(jni->CallBooleanMethod(jni->GetObjectClass(array), is_array));
    assert(!jni->ExceptionCheck());
    jni->SetStaticObjectField(unity, current_activity, nullptr);
    assert(!jni->GetStaticObjectField(unity, current_activity));
    assert(jni->IsSameObject(jni->GetStaticObjectField(unity, current_context), actual_activity));
    jni->SetStaticObjectField(unity, current_activity, actual_activity);
    assert(jni->IsSameObject(jni->GetStaticObjectField(unity, current_activity), actual_activity) && !jni->ExceptionCheck());
    auto reflected = find(method_lookup, child, "value", "()I");
    assert(reflected && !jni->ExceptionCheck());
    auto method_type = jni->FindClass("java/lang/reflect/Method");
    assert(jni->IsInstanceOf(reflected, method_type));
    auto method = jni->FromReflectedMethod(reflected);
    auto instance = jni->NewObject(cl, jni->GetMethodID(cl, "<init>", "(I)V"), static_cast<jint>(27));
    auto instance_hash = jni->CallStaticIntMethod(system, identity_hash, instance);
    jint overridden_hash = ~instance_hash;
    owner->HookInstanceFunction(env.get(), "hashCode", [overridden_hash]() -> jint { return overridden_hash; });
    assert(jni->CallIntMethod(instance, object_hash) == overridden_hash);
    assert(jni->CallStaticIntMethod(system, identity_hash, instance) == instance_hash);
    assert(jni->CallIntMethod(instance, method) == 27 && !jni->ExceptionCheck());
    assert(jni->IsSameObject(jni->CallObjectMethod(reflected, jni->GetMethodID(method_type, "getDeclaringClass", "()Ljava/lang/Class;")), cl));
    auto static_reflected = find(method_lookup, cl, "staticValue", "()I", true);
    auto static_method = jni->FromReflectedMethod(static_reflected);
    assert(static_method && jni->CallStaticIntMethod(cl, static_method) == 42);
    assert(jni->CallIntMethod(static_reflected, jni->GetMethodID(method_type, "getModifiers", "()I")) == 9);
    assert(jni->FromReflectedMethod(jni->ToReflectedMethod(cl, static_method, JNI_TRUE)) == static_method);
    assert(jni->FromReflectedMethod(find(method_lookup, cl, "pick", "(Landroid.content.ContextWrapper;)I")) ==
        jni->GetMethodID(cl, "pick", "(Landroid/app/Activity;)I"));
    auto field = find(field_lookup, child, "number", "I");
    assert(field && !jni->ExceptionCheck());
    auto field_type = jni->FindClass("java/lang/reflect/Field");
    assert(jni->IsInstanceOf(field, field_type));
    auto field_id = jni->FromReflectedField(field);
    assert(field_id && jni->GetIntField(instance, field_id) == 27);
    jni->SetIntField(instance, field_id, 83);
    assert(jni->GetIntField(instance, field_id) == 83 && jni->CallIntMethod(instance, method) == 83);
    assert(jni->IsSameObject(jni->CallObjectMethod(field, jni->GetMethodID(field_type, "getDeclaringClass", "()Ljava/lang/Class;")), cl));
    auto static_field = find(field_lookup, cl, "STATIC_NUMBER", "I", true);
    assert(static_field && jni->GetStaticIntField(cl, jni->FromReflectedField(static_field)) == 91);
    assert(jni->CallIntMethod(static_field, jni->GetMethodID(field_type, "getModifiers", "()I")) == 9);
    auto signature = jni->CallStaticObjectMethod(helper, jni->GetStaticMethodID(helper, "getFieldSignature", "(Ljava/lang/reflect/Field;)Ljava/lang/String;"), field);
    auto text = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env.get(), signature);
    assert(text && *text == "I");
    assert(jni->FromReflectedField(jni->ToReflectedField(cl, field_id, JNI_FALSE)) == field_id);
    for (auto query : {std::make_pair("value", "()V"), {"missing", "()I"}, {"<init>", "(I)V"}}) {
        assert(!find(method_lookup, cl, query.first, query.second) && jni->ExceptionCheck());
        assert(jni->IsInstanceOf(jni->ExceptionOccurred(), jni->FindClass("java/lang/NoSuchMethodError")));
        jni->ExceptionClear();
    }
    assert(!find(method_lookup, cl, "staticValue", "()I") && jni->ExceptionCheck());
    jni->ExceptionClear();
    assert(!find(field_lookup, cl, "number", "J") && jni->ExceptionCheck());
    assert(jni->IsInstanceOf(jni->ExceptionOccurred(), jni->FindClass("java/lang/NoSuchFieldError")));
    jni->ExceptionClear();
    assert(!find(field_lookup, cl, "number", "I", true) && jni->ExceptionCheck());
    jni->ExceptionClear();
    assert(!find(method_lookup, nullptr, "value", "()I") && jni->ExceptionCheck());
    jni->ExceptionClear();
    assert(!find(field_lookup, nullptr, "number", "I") && jni->ExceptionCheck());
    jni->ExceptionClear();
    auto retained_owner = jni->NewGlobalRef(cl);
    auto retained_helper = jni->NewGlobalRef(helper);
    auto repeat_lookup = [&] {
        JNIEnv* thread_jni = nullptr;
        assert(vm->GetJavaVM()->AttachCurrentThread(&thread_jni, nullptr) == JNI_OK);
        for (int i = 0; i < 16; ++i) {
            assert(thread_jni->PushLocalFrame(8) == JNI_OK);
            auto found = thread_jni->CallStaticObjectMethod(reinterpret_cast<jclass>(retained_helper), method_lookup,
                retained_owner, thread_jni->NewStringUTF("value"), thread_jni->NewStringUTF("()I"), JNI_FALSE);
            assert(thread_jni->FromReflectedMethod(found) == method && !thread_jni->ExceptionCheck());
            auto found_field = thread_jni->CallStaticObjectMethod(reinterpret_cast<jclass>(retained_helper), field_lookup,
                retained_owner, thread_jni->NewStringUTF("number"), thread_jni->NewStringUTF("I"), JNI_FALSE);
            assert(thread_jni->FromReflectedField(found_field) == field_id && !thread_jni->ExceptionCheck());
            thread_jni->PopLocalFrame(nullptr);
        }
        vm->GetJavaVM()->DetachCurrentThread();
    };
    std::thread first(repeat_lookup), second(repeat_lookup);
    first.join(); second.join();
    jni->DeleteGlobalRef(retained_owner);
    jni->DeleteGlobalRef(retained_helper);
}
