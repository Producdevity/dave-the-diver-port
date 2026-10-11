#pragma once
#include "apk_metadata.h"

class PackageManager : public jnivm::Object {};
class PackageInfo : public jnivm::Object {
public:
    std::shared_ptr<jnivm::String> packageName, versionName;
    jint versionCode = 171;
    // APK metadata has no Android installation history.
    jlong firstInstallTime = 0;
    std::shared_ptr<ApplicationInfo> applicationInfo;
};
static std::shared_ptr<PackageManager> package_manager;
static std::shared_ptr<Bundle> application_metadata;

static bool queryOwnPackage(jnivm::ENV* env, const std::shared_ptr<jnivm::String>& name, jint flags) {
    if (!name || *name != "com.mintrocket.drmobile") {
        javaError(env, "android/content/pm/PackageManager$NameNotFoundException", name ? static_cast<std::string>(*name) : "null package");
        return false;
    }
    if (flags & ~128) {
        std::fprintf(stderr, "UNIMPLEMENTED package query flags: 0x%x\n", flags);
        _exit(91);
    }
    return true;
}

static std::shared_ptr<ApplicationInfo> applicationInfo(jint flags) {
    auto info = std::make_shared<ApplicationInfo>(*application_info);
    info->metaData = flags & 128 ? application_metadata : nullptr;
    return info;
}

static jboolean bundleBoolean(Bundle* self, std::shared_ptr<jnivm::String> key, jboolean fallback) {
    if (!key) return fallback;
    auto it = self->booleans.find(*key);
    return it == self->booleans.end() ? fallback : it->second;
}

static jint bundleInt(Bundle* self, std::shared_ptr<jnivm::String> key, jint fallback) {
    if (!key) return fallback;
    auto it = self->integers.find(*key);
    return it == self->integers.end() ? fallback : it->second;
}

static void registerPackageInfo(jnivm::ENV* env) {
    auto bundle = env->GetClass("android/os/Bundle");
    bundle->HookInstanceFunction(env, "getBoolean", &bundleBoolean);
    bundle->HookInstanceFunction(env, "getBoolean", [](Bundle* self, std::shared_ptr<jnivm::String> key) { return bundleBoolean(self, key, JNI_FALSE); });
    bundle->HookInstanceFunction(env, "getInt", &bundleInt);
    bundle->HookInstanceFunction(env, "getInt", [](Bundle* self, std::shared_ptr<jnivm::String> key) { return bundleInt(self, key, 0); });
    bundle->HookInstanceFunction(env, "getString", [](Bundle* self, std::shared_ptr<jnivm::String> key) -> std::shared_ptr<jnivm::String> {
        if (!key) return nullptr;
        auto it = self->strings.find(*key);
        return it == self->strings.end() ? nullptr : std::make_shared<jnivm::String>(it->second);
    });
    bundle->HookInstanceFunction(env, "containsKey", [](Bundle* self, std::shared_ptr<jnivm::String> key) -> jboolean {
        return key && (self->booleans.count(*key) || self->integers.count(*key) || self->strings.count(*key));
    });
    application_metadata = std::make_shared<Bundle>();
    application_metadata->clazz = bundle;
    populateMetadata(*application_metadata);
    auto app = env->GetClass("android/content/pm/ApplicationInfo");
    app->HookInstanceProperty(env, "metaData", &ApplicationInfo::metaData);
    app->HookInstanceProperty(env, "minSdkVersion", &ApplicationInfo::minSdkVersion);
    auto info = env->GetClass<PackageInfo>("android/content/pm/PackageInfo");
    info->HookInstanceProperty(env, "packageName", &PackageInfo::packageName);
    info->HookInstanceProperty(env, "versionName", &PackageInfo::versionName);
    info->HookInstanceProperty(env, "versionCode", &PackageInfo::versionCode);
    info->HookInstanceProperty(env, "firstInstallTime", &PackageInfo::firstInstallTime);
    info->HookInstanceProperty(env, "applicationInfo", &PackageInfo::applicationInfo);
    info->HookInstanceFunction(env, "getLongVersionCode", [](PackageInfo* self) -> jlong { return self->versionCode; });
    auto manager = env->GetClass<PackageManager>("android/content/pm/PackageManager");
    manager->HookInstanceFunction(env, "getInstallerPackageName", [](jnivm::ENV* e, std::shared_ptr<jnivm::String> name) -> std::shared_ptr<jnivm::String> {
        if (!name || *name != "com.mintrocket.drmobile") {
            javaError(e, "java/lang/IllegalArgumentException", "Package is not installed in this runtime");
            return nullptr;
        }
        std::fprintf(stderr, "PackageManager installer: absent (no Android package installer)\n");
        return nullptr;
    });
    manager->HookGetterFunction(env, "PERMISSION_GRANTED", []() -> jint { return 0; });
    manager->HookGetterFunction(env, "PERMISSION_DENIED", []() -> jint { return -1; });
    for (auto item : {std::make_pair("FEATURE_AUDIO_LOW_LATENCY", "android.hardware.audio.low_latency"),
                      std::make_pair("FEATURE_AUDIO_PRO", "android.hardware.audio.pro")})
        manager->HookGetterFunction(env, item.first, [value = item.second] { return std::make_shared<jnivm::String>(value); });
    env->GetClass("android/content/Context")->HookInstanceFunction(env, "checkCallingOrSelfPermission", [](jnivm::ENV* e, std::shared_ptr<jnivm::String> permission) -> jint {
        if (!permission) { javaError(e, "java/lang/IllegalArgumentException", "null permission"); return -1; }
        for (const auto* requested : requested_permissions) {
            if (*permission == requested) {
                // Normal install-time permission; the runtime exposes native Linux sockets.
                if (*permission == "android.permission.INTERNET") return 0;
                std::fprintf(stderr, "UNIMPLEMENTED declared permission policy: %s\n", permission->c_str());
                _exit(91);
            }
        }
        std::fprintf(stderr, "Permission %s denied: not requested in original APK\n", permission->c_str());
        return -1;
    });
    package_manager = std::make_shared<PackageManager>();
    package_manager->clazz = manager;
    manager->HookInstanceFunction(env, "hasSystemFeature", [](jnivm::ENV* e, std::shared_ptr<jnivm::String> name) -> jboolean {
        if (!name) { javaError(e, "java/lang/NullPointerException", "null system feature"); return JNI_FALSE; }
        if (*name == "org.chromium.arc" || *name == "org.chromium.arc.device_management") {
            std::fprintf(stderr, "PackageManager feature=%s available=false (runtime has no ChromeOS ARC service)\n", name->c_str());
            return JNI_FALSE;
        }
        if (*name == "android.hardware.audio.low_latency" || *name == "android.hardware.audio.pro") {
            std::fprintf(stderr, "PackageManager feature=%s available=false (SDL backend provides no latency guarantee)\n", name->c_str());
            return JNI_FALSE;
        }
        std::fprintf(stderr, "UNIMPLEMENTED system feature query: %s\n", name->c_str());
        _exit(91);
    });
    manager->HookInstanceFunction(env, "getApplicationInfo", [](jnivm::ENV* e, PackageManager*, std::shared_ptr<jnivm::String> name, jint flags) -> std::shared_ptr<ApplicationInfo> {
        return queryOwnPackage(e, name, flags) ? applicationInfo(flags) : nullptr;
    });
    manager->HookInstanceFunction(env, "getPackageInfo", [](jnivm::ENV* e, PackageManager*, std::shared_ptr<jnivm::String> name, jint flags) -> std::shared_ptr<PackageInfo> {
        if (!queryOwnPackage(e, name, flags)) return nullptr;
        auto result = std::make_shared<PackageInfo>();
        result->clazz = e->GetClass("android/content/pm/PackageInfo");
        result->packageName = std::make_shared<jnivm::String>("com.mintrocket.drmobile");
        result->versionName = std::make_shared<jnivm::String>("1.0.41");
        result->applicationInfo = applicationInfo(flags);
        return result;
    });
    env->GetClass("android/content/Context")->HookInstanceFunction(env, "getPackageManager", [] { return package_manager; });
}
