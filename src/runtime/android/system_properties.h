#pragma once

static std::mutex system_properties_mutex;
static std::map<std::string, std::shared_ptr<jnivm::String>> system_properties;

static bool propertyKey(jnivm::ENV* env, const std::shared_ptr<jnivm::String>& key) {
    if (!key) { javaError(env, "java/lang/NullPointerException", "null property key"); return false; }
    if (key->empty()) { javaError(env, "java/lang/IllegalArgumentException", "empty property key"); return false; }
    return true;
}
static std::shared_ptr<jnivm::String> getSystemProperty(jnivm::ENV* env, std::shared_ptr<jnivm::String> key,
                                                      std::shared_ptr<jnivm::String> fallback) {
    if (!propertyKey(env, key)) return nullptr;
    std::lock_guard<std::mutex> lock(system_properties_mutex);
    auto found = system_properties.find(*key);
    return found == system_properties.end() ? fallback : found->second;
}
static std::shared_ptr<jnivm::String> changeSystemProperty(jnivm::ENV* env, std::shared_ptr<jnivm::String> key,
                                                         std::shared_ptr<jnivm::String> value) {
    if (!propertyKey(env, key)) return nullptr;
    std::lock_guard<std::mutex> lock(system_properties_mutex);
    auto found = system_properties.find(*key);
    auto previous = found == system_properties.end() ? nullptr : found->second;
    if (value) system_properties[*key] = std::move(value);
    else system_properties.erase(*key);
    return previous;
}
static std::shared_ptr<jnivm::String> networkProxySettings(jnivm::ENV* env, std::shared_ptr<jnivm::String> url) {
    if (!url) { javaError(env, "java/lang/NullPointerException", "null proxy URL"); return nullptr; }
    const char* prefix = url->compare(0, 5, "http:") == 0 ? "http" : url->compare(0, 6, "https:") == 0 ? "https" : nullptr;
    if (!prefix) return nullptr;
    std::lock_guard<std::mutex> lock(system_properties_mutex);
    auto value = [](const std::string& key) -> std::string {
        auto found = system_properties.find(key);
        return found == system_properties.end() ? std::string() : std::string(*found->second);
    };
    auto host = value(std::string(prefix) + ".proxyHost");
    if (host.empty()) return nullptr;
    auto port = value(std::string(prefix) + ".proxyPort");
    if (!port.empty()) host += ":" + port;
    auto exclusions = value("http.nonProxyHosts");
    if (!exclusions.empty()) host += "\n" + exclusions;
    return std::make_shared<jnivm::String>(host);
}
static void registerSystemProperties(jnivm::ENV* env) {
    auto system = env->GetClass("java/lang/System");
    system->Hook(env, "getProperty", &getSystemProperty);
    system->Hook(env, "getProperty", [](jnivm::ENV* e, std::shared_ptr<jnivm::String> key) { return getSystemProperty(e, key, nullptr); });
    system->Hook(env, "setProperty", [](jnivm::ENV* e, std::shared_ptr<jnivm::String> key, std::shared_ptr<jnivm::String> value) -> std::shared_ptr<jnivm::String> {
        if (!propertyKey(e, key)) return nullptr;
        if (!value) { javaError(e, "java/lang/NullPointerException", "null property value"); return nullptr; }
        return changeSystemProperty(e, key, std::move(value));
    });
    system->Hook(env, "clearProperty", [](jnivm::ENV* e, std::shared_ptr<jnivm::String> key) { return changeSystemProperty(e, key, nullptr); });
    env->GetClass("com/unity3d/player/UnityPlayer")->HookInstanceFunction(env, "getNetworkProxySettings", &networkProxySettings);
}
