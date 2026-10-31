#pragma once
#include <fstream>
#include <sstream>
#include <strings.h>

struct bio_st;
struct x509_st;

class TrustCrypto {
    void* library = nullptr;
    template<class T> T symbol(const char* name) {
        auto address = dlsym(library, name);
        if (!address) throw std::runtime_error(std::string("Firmware libcrypto lacks ") + name);
        return reinterpret_cast<T>(address);
    }
public:
    bio_st* (*new_buffer)(const void*, int);
    int (*free_buffer)(bio_st*);
    x509_st* (*read_certificate)(bio_st*, x509_st**, int (*)(char*, int, int, void*), void*);
    int (*encode_certificate)(const x509_st*, unsigned char**);
    void (*free_certificate)(x509_st*);
    const char* (*default_file)();
    TrustCrypto() {
        for (const char* name : {"libcrypto.so.3", "libcrypto.so.1.1"}) {
            library = dlopen(name, RTLD_NOW | RTLD_LOCAL);
            if (library) break;
        }
        if (!library) throw std::runtime_error("Firmware OpenSSL is unavailable");
        try {
            new_buffer = symbol<decltype(new_buffer)>("BIO_new_mem_buf");
            free_buffer = symbol<decltype(free_buffer)>("BIO_free");
            read_certificate = symbol<decltype(read_certificate)>("PEM_read_bio_X509");
            encode_certificate = symbol<decltype(encode_certificate)>("i2d_X509");
            free_certificate = symbol<decltype(free_certificate)>("X509_free");
            default_file = symbol<decltype(default_file)>("X509_get_default_cert_file");
        } catch (...) { dlclose(library); throw; }
    }
    TrustCrypto(const TrustCrypto&) = delete;
    TrustCrypto& operator=(const TrustCrypto&) = delete;
    ~TrustCrypto() { dlclose(library); }
    std::vector<jbyte> decode(const std::string& pem) const {
        std::unique_ptr<bio_st, decltype(free_buffer)> buffer(new_buffer(pem.data(), static_cast<int>(pem.size())), free_buffer);
        if (!buffer) throw std::runtime_error("Cannot allocate certificate reader");
        std::unique_ptr<x509_st, decltype(free_certificate)> certificate(read_certificate(buffer.get(), nullptr, nullptr, nullptr), free_certificate);
        if (!certificate) throw std::runtime_error("Invalid X.509 certificate in trust bundle");
        const int length = encode_certificate(certificate.get(), nullptr);
        if (length <= 0 || length > 256 * 1024) throw std::runtime_error("Invalid certificate encoding size");
        std::vector<jbyte> bytes(length);
        auto destination = reinterpret_cast<unsigned char*>(bytes.data());
        if (encode_certificate(certificate.get(), &destination) != length)
            throw std::runtime_error("Cannot encode trust certificate");
        return bytes;
    }
};

static std::vector<std::vector<jbyte>> readTrustBundle(const std::string& path, const TrustCrypto& crypto) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("Cannot open CA bundle: " + path);
    const auto length = file.tellg();
    if (length <= 0 || length > 8 * 1024 * 1024) throw std::runtime_error("Invalid CA bundle size");
    std::string text(static_cast<size_t>(length), '\0');
    file.seekg(0);
    if (!file.read(text.data(), length)) throw std::runtime_error("Cannot read CA bundle");
    std::istringstream lines(text);
    std::string line, pem;
    std::vector<std::vector<jbyte>> certificates;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (pem.empty()) {
            // RFC 7468 allows explanatory text between blocks (curl and Mozilla bundles name each root);
            // other block types such as TRUSTED CERTIFICATE carry no plain certificate.
            if (line == "-----BEGIN CERTIFICATE-----") pem = line + '\n';
        } else {
            if (line != "-----END CERTIFICATE-----" && line.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=") != std::string::npos)
                throw std::runtime_error("Malformed CA certificate block");
            pem += line + '\n';
            if (pem.size() > 256 * 1024) throw std::runtime_error("CA certificate block too large");
            if (line == "-----END CERTIFICATE-----") {
                certificates.push_back(crypto.decode(pem));
                if (certificates.size() > 4096) throw std::runtime_error("Too many CA certificates");
                pem.clear();
            }
        }
    }
    if (!pem.empty() || certificates.empty()) throw std::runtime_error("Incomplete or empty CA bundle");
    return certificates;
}

static std::string defaultTrustBundle(const TrustCrypto& crypto) {
    if (const char* override_path = std::getenv("SSL_CERT_FILE")) return override_path;
    const char* compiled = crypto.default_file();
    if (compiled && access(compiled, R_OK) == 0) return compiled;
    return "/etc/ssl/certs/ca-certificates.crt";
}

class KeyStore : public jnivm::Object {};
class Certificate : public jnivm::Object {
public:
    const std::vector<jbyte> encoded;
    explicit Certificate(std::vector<jbyte> bytes) : encoded(std::move(bytes)) {}
};
class X509Certificate : public Certificate { public: using Certificate::Certificate; };
class TrustManager : public jnivm::Object {};
class X509TrustManager : public TrustManager {
public:
    std::vector<std::shared_ptr<X509Certificate>> issuers;
};
class TrustManagerFactory : public jnivm::Object {
public:
    std::mutex mutex;
    std::shared_ptr<X509TrustManager> manager;
};

static void initializeTrustFactory(jnivm::ENV* env, TrustManagerFactory* self, std::shared_ptr<KeyStore> store) {
    if (store) { javaError(env, "java/security/KeyStoreException", "Custom KeyStore is unsupported"); return; }
    auto manager = std::make_shared<X509TrustManager>();
    manager->clazz = env->GetClass("javax/net/ssl/X509TrustManager");
    try {
        TrustCrypto crypto;
        auto path = defaultTrustBundle(crypto);
        for (auto& bytes : readTrustBundle(path, crypto)) {
            auto certificate = std::make_shared<X509Certificate>(std::move(bytes));
            certificate->clazz = env->GetClass("java/security/cert/X509Certificate");
            manager->issuers.push_back(std::move(certificate));
        }
        std::fprintf(stderr, "TLS trust bundle %s: %zu certificates\n", path.c_str(), manager->issuers.size());
    } catch (const std::exception& error) {
        // Android's init(null) always succeeds, and Unity's job threads leave a pending exception uncleared,
        // which makes their next JNI call fail; an unusable bundle therefore trusts no roots instead.
        manager->issuers.clear();
        std::fprintf(stderr, "TLS trust bundle unavailable: %s; HTTPS has no trusted roots\n", error.what());
    }
    std::lock_guard<std::mutex> lock(self->mutex);
    self->manager = std::move(manager);
}

static void registerTrustStore(jnivm::ENV* env) {
    env->GetClass<KeyStore>("java/security/KeyStore");
    auto certificate = env->GetClass<Certificate>("java/security/cert/Certificate");
    certificate->HookInstanceFunction(env, "getEncoded", [](Certificate* self) {
        return std::make_shared<jnivm::Array<jbyte>>(self->encoded);
    });
    env->GetClass<X509Certificate>("java/security/cert/X509Certificate");
    env->GetClass<TrustManager>("javax/net/ssl/TrustManager");
    auto manager = env->GetClass<X509TrustManager>("javax/net/ssl/X509TrustManager");
    manager->HookInstanceFunction(env, "getAcceptedIssuers", [](X509TrustManager* self) {
        auto result = std::make_shared<jnivm::Array<X509Certificate>>(static_cast<jsize>(self->issuers.size()));
        for (size_t i = 0; i < self->issuers.size(); ++i) (*result)[static_cast<jsize>(i)] = self->issuers[i];
        return result;
    });
    auto factory = env->GetClass<TrustManagerFactory>("javax/net/ssl/TrustManagerFactory");
    factory->Hook(env, "getDefaultAlgorithm", [] { return std::make_shared<jnivm::String>("PKIX"); });
    factory->Hook(env, "getInstance", [](jnivm::ENV* e, std::shared_ptr<jnivm::String> algorithm) -> std::shared_ptr<TrustManagerFactory> {
        if (!algorithm) { javaError(e, "java/lang/NullPointerException", "null trust algorithm"); return nullptr; }
        if (strcasecmp(algorithm->c_str(), "PKIX") && strcasecmp(algorithm->c_str(), "X509")) {
            javaError(e, "java/security/NoSuchAlgorithmException", "Unsupported trust algorithm"); return nullptr;
        }
        auto result = std::make_shared<TrustManagerFactory>();
        result->clazz = e->GetClass("javax/net/ssl/TrustManagerFactory");
        return result;
    });
    factory->HookInstanceFunction(env, "init", &initializeTrustFactory);
    factory->HookInstanceFunction(env, "getTrustManagers", [](jnivm::ENV* e, TrustManagerFactory* self) -> std::shared_ptr<jnivm::Array<TrustManager>> {
        std::lock_guard<std::mutex> lock(self->mutex);
        if (!self->manager) { javaError(e, "java/lang/IllegalStateException", "TrustManagerFactory is not initialized"); return nullptr; }
        auto result = std::make_shared<jnivm::Array<TrustManager>>(1);
        (*result)[0] = self->manager;
        return result;
    });
    for (auto edge : {std::make_pair("java/security/KeyStore", "java/lang/Object"),
                      std::make_pair("java/security/cert/Certificate", "java/lang/Object"),
                      std::make_pair("java/security/cert/X509Certificate", "java/security/cert/Certificate"),
                      std::make_pair("javax/net/ssl/TrustManager", "java/lang/Object"),
                      std::make_pair("javax/net/ssl/X509TrustManager", "javax/net/ssl/TrustManager"),
                      std::make_pair("javax/net/ssl/TrustManagerFactory", "java/lang/Object"),
                      std::make_pair("java/security/GeneralSecurityException", "java/lang/Exception"),
                      std::make_pair("java/security/NoSuchAlgorithmException", "java/security/GeneralSecurityException"),
                      std::make_pair("java/security/KeyStoreException", "java/security/GeneralSecurityException")}) {
        env->GetClass(edge.first)->baseclasses = [parent = edge.second](jnivm::ENV* e) {
            return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass(parent)};
        };
    }
}
