#pragma once

class ConstructorFixture : public jnivm::Object { public: int value = 0; };
static void testConstructorReflection(JNIEnv* jni) {
    auto env = vm->GetEnv();
    auto owner = env->GetClass<ConstructorFixture>("fixture/Constructed");
    auto make = [](jnivm::ENV* e, int value) {
        auto object = std::make_shared<ConstructorFixture>();
        object->clazz = e->GetClass("fixture/Constructed");
        object->value = value;
        return object;
    };
    owner->Hook(env.get(), "<init>", [make](jnivm::ENV* e, jint value) { return make(e, value); });
    owner->Hook(env.get(), "<init>", [make](jnivm::ENV* e, jlong) { return make(e, 2); });
    owner->Hook(env.get(), "<init>", [make](jnivm::ENV* e, std::shared_ptr<Context>) { return make(e, 3); });
    owner->Hook(env.get(), "<init>", [make](jnivm::ENV* e, std::shared_ptr<Activity>) { return make(e, 4); });
    owner->Hook(env.get(), "<init>", [make](jnivm::ENV* e, std::shared_ptr<jnivm::Array<jnivm::String>>) { return make(e, 5); });
    auto cl = reinterpret_cast<jclass>(owner.get());
    auto helper = jni->FindClass("com/unity3d/player/ReflectionHelper");
    auto lookup = jni->GetStaticMethodID(helper, "getConstructorID", "(Ljava/lang/Class;Ljava/lang/String;)Ljava/lang/reflect/Constructor;");
    auto find = [&](jclass type, const char* signature) {
        return jni->CallStaticObjectMethod(helper, lookup, type, jni->NewStringUTF(signature));
    };
    auto reflected = find(cl, "(I)V");
    auto constructor_type = jni->FindClass("java/lang/reflect/Constructor");
    assert(reflected && !jni->ExceptionCheck() && jni->IsInstanceOf(reflected, constructor_type));
    assert(!jni->IsInstanceOf(reflected, jni->FindClass("java/lang/reflect/Method")));
    auto id = jni->FromReflectedMethod(reflected);
    assert(id && id == jni->GetMethodID(cl, "<init>", "(I)V"));
    jvalue arguments[1]{};
    arguments[0].i = 37;
    auto instance = jni->NewObjectA(cl, id, arguments);
    auto object = jnivm::JNITypes<std::shared_ptr<ConstructorFixture>>::JNICast(env.get(), instance);
    assert(object && object->value == 37 && !jni->ExceptionCheck());
    auto declaring = jni->GetMethodID(constructor_type, "getDeclaringClass", "()Ljava/lang/Class;");
    auto modifiers = jni->GetMethodID(constructor_type, "getModifiers", "()I");
    auto parameters = jni->GetMethodID(constructor_type, "getParameterTypes", "()[Ljava/lang/Class;");
    assert(jni->IsSameObject(jni->CallObjectMethod(reflected, declaring), cl));
    assert(jni->CallIntMethod(reflected, modifiers) == 1);
    auto types = reinterpret_cast<jobjectArray>(jni->CallObjectMethod(reflected, parameters));
    assert(jni->GetArrayLength(types) == 1);
    assert(jni->IsSameObject(jni->GetObjectArrayElement(types, 0), jni->FindClass("int")));
    auto roundtrip = jni->ToReflectedMethod(cl, id, JNI_FALSE);
    assert(roundtrip && jni->IsInstanceOf(roundtrip, constructor_type) && jni->FromReflectedMethod(roundtrip) == id);
    assert(!jni->ToReflectedMethod(cl, id, JNI_TRUE));
    assert(!jni->ToReflectedMethod(jni->FindClass("java/lang/Object"), id, JNI_FALSE));
    assert(jni->FromReflectedMethod(find(cl, "(J)V")) == jni->GetMethodID(cl, "<init>", "(J)V"));
    assert(jni->FromReflectedMethod(find(cl, "(Landroid/content/Context;)V")) == jni->GetMethodID(cl, "<init>", "(Landroid/content/Context;)V"));
    assert(jni->FromReflectedMethod(find(cl, "(Landroid/app/Activity;)V")) == jni->GetMethodID(cl, "<init>", "(Landroid/app/Activity;)V"));
    assert(jni->FromReflectedMethod(find(cl, "(Landroid.app.Activity;)V")) == jni->GetMethodID(cl, "<init>", "(Landroid/app/Activity;)V"));
    assert(jni->FromReflectedMethod(find(cl, "(Landroid/content/ContextWrapper;)V")) == jni->GetMethodID(cl, "<init>", "(Landroid/app/Activity;)V"));
    assert(jni->FromReflectedMethod(find(cl, "([Ljava/lang/Object;)V")) == jni->GetMethodID(cl, "<init>", "([Ljava/lang/String;)V"));
    assert(reflectionAssignable(env.get(), "[[I", "[Ljava/lang/Object;"));
    assert(!reflectionAssignable(env.get(), "[I", "[J"));
    assert(reflectionAssignable(env.get(), "[I", "Ljava/lang/Cloneable;"));
    auto child = env->GetClass("fixture/Child");
    child->baseclasses = [owner](jnivm::ENV*) { return std::vector<std::shared_ptr<jnivm::Class>>{owner}; };
    for (auto query : {std::make_pair(cl, "(D)V"), {cl, "()V"}, {cl, "(I)I"}, {cl, "([[V)V"},
                       {reinterpret_cast<jclass>(child.get()), "(I)V"}}) {
        assert(!find(query.first, query.second));
        assert(jni->IsInstanceOf(jni->ExceptionOccurred(), jni->FindClass("java/lang/NoSuchMethodError")));
        jni->ExceptionClear();
    }
    assert(!find(nullptr, "()V") && jni->ExceptionCheck());
    jni->ExceptionClear();
    auto retained = jni->NewGlobalRef(reflected);
    std::thread worker([&] {
        JNIEnv* thread_jni = nullptr;
        assert(vm->GetJavaVM()->AttachCurrentThread(&thread_jni, nullptr) == JNI_OK);
        assert(thread_jni->FromReflectedMethod(retained) == id);
        vm->GetJavaVM()->DetachCurrentThread();
    });
    worker.join();
    jni->DeleteGlobalRef(retained);
    assert(!jni->ExceptionCheck());
}
