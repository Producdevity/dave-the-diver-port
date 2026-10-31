#pragma once

static void testTrustStore(JNIEnv* jni) {
    char directory[] = "/tmp/dave-trust-XXXXXX";
    assert(mkdtemp(directory));
    const std::filesystem::path root = directory;
    struct Cleanup {
        std::filesystem::path root;
        ~Cleanup() { std::filesystem::remove_all(root); }
    } cleanup{root};
    auto runOpenSsl = [&](std::string command) {
        const std::string prefix = "/tmp/trust-";
        size_t offset = 0;
        while ((offset = command.find(prefix, offset)) != std::string::npos) {
            const auto path = root.string() + "/trust-";
            command.replace(offset, prefix.size(), path);
            offset += path.size();
        }
        return std::system(command.c_str());
    };
    assert(jni->PushLocalFrame(128) == JNI_OK);
    const char* previous = std::getenv("SSL_CERT_FILE");
    const bool had_previous = previous != nullptr;
    const std::string previous_path = previous ? previous : "";
    auto fileBytes = [](const char* path) {
        std::ifstream file(path, std::ios::binary);
        assert(file);
        return std::string(std::istreambuf_iterator<char>(file), {});
    };
    assert(runOpenSsl("openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -days 1 -subj /CN=TrustFixtureOne -keyout /tmp/trust-key.pem -out /tmp/trust-one.pem >/dev/null 2>&1") == 0);
    assert(runOpenSsl("openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -days 1 -subj /CN=TrustFixtureTwo -keyout /tmp/trust-key.pem -out /tmp/trust-two.pem >/dev/null 2>&1") == 0);
    assert(runOpenSsl("openssl x509 -in /tmp/trust-one.pem -outform DER -out /tmp/trust-one.der && openssl x509 -in /tmp/trust-two.pem -outform DER -out /tmp/trust-two.der") == 0);
    unlink((root / "trust-key.pem").c_str());
    const auto one = fileBytes((root / "trust-one.pem").c_str());
    const auto two = fileBytes((root / "trust-two.pem").c_str());
    const std::vector<std::string> expected{fileBytes((root / "trust-one.der").c_str()), fileBytes((root / "trust-two.der").c_str())};
    auto writeBundle = [&](const std::string& text) {
        std::ofstream bundle((root / "trust-bundle.pem").c_str(), std::ios::binary | std::ios::trunc);
        bundle << text;
        assert(bundle.good());
    };
    writeBundle("##\n## Bundle of CA Root Certificates\n##\n\nTrust Fixture One\n=================\n" + one +
                "\n-----BEGIN TRUSTED CERTIFICATE-----\nAAAA\n-----END TRUSTED CERTIFICATE-----\n\nTrust Fixture Two\n=================\n" + two);
    assert(setenv("SSL_CERT_FILE", (root / "trust-bundle.pem").c_str(), 1) == 0);
    const auto type = jni->FindClass("javax/net/ssl/TrustManagerFactory");
    const auto algorithm = jni->GetStaticMethodID(type, "getDefaultAlgorithm", "()Ljava/lang/String;");
    const auto create = jni->GetStaticMethodID(type, "getInstance", "(Ljava/lang/String;)Ljavax/net/ssl/TrustManagerFactory;");
    const auto initialize = jni->GetMethodID(type, "init", "(Ljava/security/KeyStore;)V");
    const auto get_managers = jni->GetMethodID(type, "getTrustManagers", "()[Ljavax/net/ssl/TrustManager;");
    const auto x509 = jni->FindClass("javax/net/ssl/X509TrustManager");
    const auto get_issuers = jni->GetMethodID(x509, "getAcceptedIssuers", "()[Ljava/security/cert/X509Certificate;");
    const auto certificate = jni->FindClass("java/security/cert/Certificate");
    const auto get_encoded = jni->GetMethodID(certificate, "getEncoded", "()[B");
    auto factory = jni->CallStaticObjectMethod(type, create, jni->CallStaticObjectMethod(type, algorithm));
    assert(factory && !jni->ExceptionCheck());
    auto expectException = [&](const char* name) {
        assert(jni->ExceptionCheck());
        auto error = jni->ExceptionOccurred();
        jni->ExceptionClear();
        assert(jni->IsInstanceOf(error, jni->FindClass(name)));
    };
    assert(!jni->CallObjectMethod(factory, get_managers));
    expectException("java/lang/IllegalStateException");
    assert(!jni->CallStaticObjectMethod(type, create, nullptr));
    expectException("java/lang/NullPointerException");
    assert(!jni->CallStaticObjectMethod(type, create, jni->NewStringUTF("unavailable")));
    expectException("java/security/NoSuchAlgorithmException");
    assert(jni->CallStaticObjectMethod(type, create, jni->NewStringUTF("pkix")));
    jni->CallVoidMethod(factory, initialize, nullptr);
    assert(!jni->ExceptionCheck());
    auto managers = reinterpret_cast<jobjectArray>(jni->CallObjectMethod(factory, get_managers));
    assert(managers && jni->GetArrayLength(managers) == 1);
    auto manager = jni->GetObjectArrayElement(managers, 0);
    assert(jni->IsInstanceOf(manager, x509));
    assert(jni->IsInstanceOf(manager, jni->FindClass("javax/net/ssl/TrustManager")));
    auto issuers = reinterpret_cast<jobjectArray>(jni->CallObjectMethod(manager, get_issuers));
    assert(issuers && jni->GetArrayLength(issuers) == 2);
    for (jsize index = 0; index < 2; ++index) {
        auto issuer = jni->GetObjectArrayElement(issuers, index);
        assert(jni->IsInstanceOf(issuer, certificate));
        assert(jni->IsInstanceOf(issuer, jni->FindClass("java/security/cert/X509Certificate")));
        auto bytes = reinterpret_cast<jbyteArray>(jni->CallObjectMethod(issuer, get_encoded));
        assert(jni->GetArrayLength(bytes) == static_cast<jsize>(expected[index].size()));
        std::string actual(expected[index].size(), '\0');
        jni->GetByteArrayRegion(bytes, 0, actual.size(), reinterpret_cast<jbyte*>(actual.data()));
        assert(actual == expected[index]);
        const jbyte changed = 0;
        jni->SetByteArrayRegion(bytes, 0, 1, &changed);
        auto copy = reinterpret_cast<jbyteArray>(jni->CallObjectMethod(issuer, get_encoded));
        jni->GetByteArrayRegion(copy, 0, actual.size(), reinterpret_cast<jbyte*>(actual.data()));
        assert(actual == expected[index]);
    }
    jni->SetObjectArrayElement(issuers, 0, nullptr);
    auto issuer_copy = reinterpret_cast<jobjectArray>(jni->CallObjectMethod(manager, get_issuers));
    assert(jni->GetObjectArrayElement(issuer_copy, 0));
    jni->SetObjectArrayElement(managers, 0, nullptr);
    auto manager_copy = reinterpret_cast<jobjectArray>(jni->CallObjectMethod(factory, get_managers));
    assert(jni->IsSameObject(jni->GetObjectArrayElement(manager_copy, 0), manager));
    auto uninitialized = jni->CallStaticObjectMethod(type, create, jni->NewStringUTF("PKIX"));
    auto acceptedIssuers = [&](jobject target) {
        jni->CallVoidMethod(target, initialize, nullptr);
        assert(!jni->ExceptionCheck());
        auto list = reinterpret_cast<jobjectArray>(jni->CallObjectMethod(target, get_managers));
        assert(list && jni->GetArrayLength(list) == 1 && !jni->ExceptionCheck());
        auto accepted = jni->CallObjectMethod(jni->GetObjectArrayElement(list, 0), get_issuers);
        return jni->GetArrayLength(reinterpret_cast<jobjectArray>(accepted));
    };
    assert(setenv("SSL_CERT_FILE", (root / "absent-trust-file.pem").c_str(), 1) == 0);
    assert(acceptedIssuers(uninitialized) == 0);
    assert(setenv("SSL_CERT_FILE", (root / "trust-bundle.pem").c_str(), 1) == 0);
    for (const std::string& invalid : {std::string(), one + "-----BEGIN CERTIFICATE-----\n", one + "-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n"}) {
        writeBundle(invalid);
        assert(acceptedIssuers(uninitialized) == 0);
    }
    auto store = std::make_shared<KeyStore>();
    store->clazz = jnivm::ENV::FromJNIEnv(jni)->GetClass("java/security/KeyStore");
    jni->CallVoidMethod(factory, initialize, reinterpret_cast<jobject>(store.get()));
    expectException("java/security/KeyStoreException");
    assert(jni->GetArrayLength(reinterpret_cast<jobjectArray>(jni->CallObjectMethod(manager, get_issuers))) == 2);
    if (had_previous) assert(setenv("SSL_CERT_FILE", previous_path.c_str(), 1) == 0);
    else assert(unsetenv("SSL_CERT_FILE") == 0);
    assert(!jni->ExceptionCheck());
    jni->PopLocalFrame(nullptr);
    puts("PASS firmware trust certificates match OpenSSL DER, preserve arrays, skip bundle text, degrade unusable stores to no roots and reject invalid factory state");
}
