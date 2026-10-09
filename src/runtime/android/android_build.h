#pragma once
#include <sys/utsname.h>

// Guest API baseline required by the original APK; not the host firmware version.
static jint androidApiLevel() { return std::getenv("DAVE_API26_PROBE") ? 26 : (std::getenv("DAVE_API33_PROBE") ? 33 : 23); }

static std::string deviceTreeModel() {
    const int fd = open("/proc/device-tree/model", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return "unknown";
    char value[256]{};
    const auto count = read(fd, value, sizeof(value) - 1);
    close(fd);
    return count > 0 && value[0] ? std::string(value, strnlen(value, count)) : "unknown";
}

static void registerAndroidBuild(jnivm::ENV* env) {
    if (application_info->minSdkVersion > androidApiLevel()) {
        std::fprintf(stderr, "APK requires API %d, runtime profile is %d\n", application_info->minSdkVersion, androidApiLevel());
        _exit(91);
    }
    utsname host{};
    if (uname(&host)) throw std::runtime_error("Cannot read host kernel version");
    auto release = std::make_shared<jnivm::String>(androidApiLevel() == 26 ? "8.0.0" : androidApiLevel() == 33 ? "13" : "6.0");
    auto build_id = std::make_shared<jnivm::String>(host.release);
    auto build_version = std::make_shared<jnivm::String>(host.version);
    auto version = env->GetClass("android/os/Build$VERSION");
    version->HookGetterFunction(env, "SDK_INT", []() -> jint { return androidApiLevel(); });
    version->HookGetterFunction(env, "SDK", [] { return std::make_shared<jnivm::String>(std::to_string(androidApiLevel())); });
    version->HookGetterFunction(env, "RELEASE", [release] { return release; });
    version->HookGetterFunction(env, "INCREMENTAL", [build_version] { return build_version; });
    version->HookGetterFunction(env, "CODENAME", [] { return std::make_shared<jnivm::String>("REL"); });
    auto build = env->GetClass("android/os/Build");
    build->HookGetterFunction(env, "ID", [build_id] { return build_id; });
    build->HookGetterFunction(env, "DISPLAY", [build_version] { return build_version; });
    auto model = std::make_shared<jnivm::String>(deviceTreeModel());
    for (const char* field : {"MODEL", "DEVICE", "PRODUCT"})
        build->HookGetterFunction(env, field, [model] { return model; });
    for (const char* field : {"UNKNOWN", "BRAND", "MANUFACTURER", "BOARD", "HARDWARE", "BOOTLOADER", "FINGERPRINT", "TYPE", "TAGS", "SERIAL", "SOC_MODEL", "SOC_MANUFACTURER"})
        build->HookGetterFunction(env, field, [] { return std::make_shared<jnivm::String>("unknown"); });
    build->HookGetterFunction(env, "CPU_ABI", [] { return std::make_shared<jnivm::String>("arm64-v8a"); });
    build->HookGetterFunction(env, "CPU_ABI2", [] { return std::make_shared<jnivm::String>(""); });
    std::fprintf(stderr, "Android guest API profile=%d; host=%s %s; device=%s\n", androidApiLevel(), host.sysname, host.release, model->c_str());
}
