#pragma once

static void testSystemProperties(JNIEnv* jni) {
    assert(jni->PushLocalFrame(64) == JNI_OK);
    auto env = jnivm::ENV::FromJNIEnv(jni);
    auto system = jni->FindClass("java/lang/System");
    auto get = jni->GetStaticMethodID(system, "getProperty", "(Ljava/lang/String;)Ljava/lang/String;");
    auto set = jni->GetStaticMethodID(system, "setProperty", "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
    auto clear = jni->GetStaticMethodID(system, "clearProperty", "(Ljava/lang/String;)Ljava/lang/String;");
    auto lookup = jni->GetMethodID(jni->FindClass("com/unity3d/player/UnityPlayerForActivityOrService"), "getNetworkProxySettings", "(Ljava/lang/String;)Ljava/lang/String;");
    auto query = [&](const char* url) {
        return jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env,
            jni->CallObjectMethod(reinterpret_cast<jobject>(player.get()), lookup, url ? jni->NewStringUTF(url) : nullptr));
    };
    auto assign = [&](const char* key, const char* value) {
        return jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env,
            jni->CallStaticObjectMethod(system, set, jni->NewStringUTF(key), value ? jni->NewStringUTF(value) : nullptr));
    };
    assert(!query("http://example.invalid") && !query("https://example.invalid"));
    assert(!assign("http.proxyHost", "proxy.invalid"));
    assert(*query("http://example.invalid") == "proxy.invalid" && !query("https://example.invalid"));
    assign("http.proxyPort", "8080");
    assign("http.nonProxyHosts", "localhost|*.internal");
    assert(*query("http://example.invalid") == "proxy.invalid:8080\nlocalhost|*.internal");
    assign("https.proxyHost", "secure.invalid");
    assign("https.proxyPort", "8443");
    assert(*query("https://example.invalid") == "secure.invalid:8443\nlocalhost|*.internal");
    assert(!query("HTTP://example.invalid") && !query("file:///tmp/test"));
    assert(*assign("http.proxyHost", "") == "proxy.invalid" && !query("http://example.invalid"));
    assert(!query(nullptr) && jni->ExceptionCheck());
    jni->ExceptionClear();
    assert(!assign("https.proxyHost", nullptr) && jni->ExceptionCheck());
    jni->ExceptionClear();
    assert(*query("https://example.invalid") == "secure.invalid:8443\nlocalhost|*.internal");
    assert(!jni->CallStaticObjectMethod(system, get, jni->NewStringUTF("")) && jni->ExceptionCheck());
    jni->ExceptionClear();
    auto fallback = jni->NewStringUTF("fallback");
    auto with_default = jni->GetStaticMethodID(system, "getProperty", "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
    assert(jni->IsSameObject(jni->CallStaticObjectMethod(system, with_default, jni->NewStringUTF("absent"), fallback), fallback));
    for (const char* key : {"http.proxyHost", "http.proxyPort", "https.proxyHost", "https.proxyPort", "http.nonProxyHosts"})
        jni->CallStaticObjectMethod(system, clear, jni->NewStringUTF(key));
    assert(system_properties.empty() && !query("https://example.invalid") && !jni->ExceptionCheck());
    jni->PopLocalFrame(nullptr);
    puts("PASS Unity HTTP/HTTPS proxy properties, exclusions, absent settings, and null/error handling");
}
