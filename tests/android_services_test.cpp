#include "../src/runtime/android/runtime.cpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include "android/constructor_reflection_test.h"
#include "android/member_reflection_test.h"
#include "android/script_proxy_test.h"
#include "android/app_shortcuts_test.h"
#include "android/game_auth_test.h"
#include "android/billing_test.h"
#include "android/cloud_sync_test.h"
#include "android/cloud_services_test.h"
#include "android/essential_services_test.h"
#include "android/system_properties_test.h"
#include "android/trust_store_test.h"
#include "android/sensors_test.h"
#include "android/vibrator_test.h"
#include "android/lofelt_haptics_test.h"

std::vector<DaveLocale> dave_preferred_locales() { return {{"en", "US"}}; }
std::vector<DaveInputDevice> dave_input_devices() { return {}; }
std::vector<DaveInputEvent> dave_input_events() { return {}; }
DaveDisplayInfo dave_graphics_display() { return {0, {1, 640, 480, 60}, {{1, 640, 480, 60}}, 1}; }
extern "C" int dave_sensor_count() { return 0; }
extern "C" bool dave_graphics_poll() { return true; }
extern "C" void* dave_graphics_window() { return nullptr; }
extern "C" void* dave_graphics_lookup(const char*) { return nullptr; }
extern "C" void dave_graphics_size(int* w, int* h) { *w = 640; *h = 480; }
extern "C" bool dave_graphics_fullscreen() { return true; }
extern "C" void dave_graphics_keep_awake(bool) {}
extern "C" bool dave_graphics_pointer(const uint32_t*, int, int, int, int) { return true; }
extern "C" void* dave_resources_open(const char* path) {
    assert(std::filesystem::is_regular_file(path));
    return new std::string(path);
}
extern "C" void dave_resources_close(void* table) { delete static_cast<std::string*>(table); }
extern "C" uint32_t dave_resources_identifier(const void*, const char* name, const char* kind, const char* package) {
    return std::string(name) == "unitySurfaceView" && std::string(kind) == "id" &&
        std::string(package) == "com.mintrocket.drmobile" ? 0x7f010001 : 0;
}

int main() {
    char directory[] = "/tmp/dave-android-XXXXXX";
    assert(mkdtemp(directory));
    const std::filesystem::path root = directory;
    struct Cleanup {
        std::filesystem::path root;
        ~Cleanup() { std::filesystem::remove_all(root); }
    } cleanup{root};
    std::filesystem::create_directories(root / "lib/arm64-v8a");
    std::filesystem::create_directory(root / "assets");
    const auto apk = root / "apk";
    std::filesystem::create_directory(apk);
    std::ofstream(apk / "base.apk");
    for (const auto& split : split_apks) std::ofstream(apk / split.file);
    assert(setenv("HOME", directory, 1) == 0);
    assert(setenv("DAVE_ASSET_ROOT", (root / "assets").c_str(), 1) == 0);
    dave_jni_set_apk_directory(apk.c_str());
    assert(dave_jni_vm());
    assert(*application_info->sourceDir == (apk / "base.apk").string());
    assert(*application_info->nativeLibraryDir == (root / "lib/arm64-v8a").string());
    for (size_t i = 0; i < sizeof(split_apks) / sizeof(split_apks[0]); ++i)
        assert(*(*application_info->splitSourceDirs)[i] == (apk / split_apks[i].file).string());
    auto jni = vm->GetJNIEnv();
    testConstructorReflection(jni);
    testMemberReflection(jni);
    testScriptProxy(jni);
    testAppShortcuts(jni);
    testCloudServices(jni);
    testEssentialServices(jni);
    testBilling(jni);
    testSystemProperties(jni);
    testTrustStore(jni);
    testSensors(jni);
    testVibrator(jni);
    testLofeltHaptics(jni);
    assert(!jni->ExceptionCheck());
    dave_android_stop_workers();
    std::puts("PASS Android service reflection, callbacks, offline failures, local saves and device adapters");
}
