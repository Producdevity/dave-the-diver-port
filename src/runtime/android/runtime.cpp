#include "runtime.h"
#include <jnivm.h>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
#include <algorithm>
#include <unistd.h>
#include <signal.h>
#include <ucontext.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/resource.h>
#include <sys/statvfs.h>
#include <cerrno>
#include <climits>
#include <thread>
#include <chrono>
#include <atomic>
#include <unordered_map>
#include <map>
#include "graphics.h"
#include "main_thread_jobs.h"
#include "split_apks.h"

static jnivm::VM *vm;
static std::string apk_directory;
extern "C" void dave_jni_set_apk_directory(const char* directory) {
    if (vm || !directory || *directory != '/') {
        std::fprintf(stderr, "Original APK directory must be set before JNI initialization\n");
        _exit(91);
    }
    apk_directory = directory;
}
class ClassLoader : public jnivm::Object {};
class StringBuilder : public jnivm::Object { public: std::string text; };
class Uri;
class Intent : public jnivm::Object { public: std::shared_ptr<Uri> data; };
class Context : public jnivm::Object {};
class ContextWrapper : public Context {};
class ContextThemeWrapper : public ContextWrapper {};
class Activity : public ContextThemeWrapper {
public:
    std::atomic<jint> requested_orientation{-1};
};
class Bundle : public jnivm::Object {
public:
    std::unordered_map<std::string, bool> booleans;
    std::unordered_map<std::string, jint> integers;
    std::unordered_map<std::string, std::string> strings;
};
class ApplicationInfo : public jnivm::Object {
public:
    std::shared_ptr<jnivm::String> nativeLibraryDir, sourceDir, publicSourceDir, dataDir;
    std::shared_ptr<jnivm::Array<jnivm::String>> splitNames, splitSourceDirs, splitPublicSourceDirs;
    jint targetSdkVersion = 36;
    jint minSdkVersion = 23;
    std::shared_ptr<Bundle> metaData;
};
class Surface : public jnivm::Object { public: void* window = nullptr; };
class Runnable : public virtual jnivm::Object {};
class UnityPlayer : public jnivm::Object { public: MainThreadJobs jobs; };
class Integer : public jnivm::Object { public: jint value = 0; };
class InterfaceProxy : public virtual jnivm::Object {
public:
    std::recursive_mutex mutex;
    jlong delegate = 0;
    std::shared_ptr<UnityPlayer> unity_owner;
    uint64_t unity_generation = 0;
    virtual ~InterfaceProxy();
};
class RunnableProxy : public InterfaceProxy, public Runnable {};
class SystemUiListener : public virtual jnivm::Object {};
class SystemUiProxy : public InterfaceProxy, public SystemUiListener {};
class SystemUiRunnableProxy : public InterfaceProxy, public SystemUiListener, public Runnable {};
class LayoutListener : public virtual jnivm::Object {};
class LayoutProxy : public InterfaceProxy, public LayoutListener {};
class DisplayListener : public virtual jnivm::Object {};
class DisplayProxy : public InterfaceProxy, public DisplayListener {};
class InputDeviceListener : public virtual jnivm::Object {};
class InputDeviceProxy : public InterfaceProxy, public InputDeviceListener {};
class AppShortcutClickListener : public virtual jnivm::Object {};
class AppShortcutClickProxy : public InterfaceProxy, public AppShortcutClickListener {};
class AssetManager : public jnivm::Object { public: std::string root; };
class File : public jnivm::Object { public: std::string path; };
class InputStream : public jnivm::Object {
public:
    int fd = -1;
    ~InputStream() { if (fd >= 0) ::close(fd); }
};
class Scanner : public jnivm::Object {
public:
    std::shared_ptr<InputStream> stream;
    std::string delimiter;
    bool consumed = false;
};
static std::shared_ptr<ClassLoader> loader;
static std::shared_ptr<Intent> intent;
static std::shared_ptr<AssetManager> assets;
static std::shared_ptr<ApplicationInfo> application_info;
static std::shared_ptr<jnivm::Object> activity;
static std::shared_ptr<Activity> unity_current_activity;
static std::shared_ptr<Context> unity_current_context;
static std::shared_ptr<UnityPlayer> player;
static std::unordered_map<std::string, std::shared_ptr<jnivm::Object>> system_services;
static MainThreadJobs ui_jobs;
static jmethodID (*method_id)(JNIEnv*, jclass, const char*, const char*);
static jmethodID (*static_method_id)(JNIEnv*, jclass, const char*, const char*);
static jfieldID (*field_id)(JNIEnv*, jclass, const char*, const char*);
static jfieldID (*static_field_id)(JNIEnv*, jclass, const char*, const char*);

template<class T> static T registeredNative(const char* type, const char* name, const char* signature) {
    for (auto& method : vm->GetEnv()->GetClass(type)->methods)
        if (method->name == name && method->signature == signature && method->native) return reinterpret_cast<T>(method->native);
    std::fprintf(stderr, "Missing original native %s.%s %s\n", type, name, signature);
    _exit(92);
}

static void javaError(jnivm::ENV* env, const char* type, const std::string& message) {
    auto exception = std::make_shared<jnivm::Throwable>();
    exception->clazz = env->GetClass(type);
    exception->except = std::make_exception_ptr(std::runtime_error(message));
    env->current_exception = exception;
}

#include "reflection.h"
#include "resources.h"
#include "script_proxy.h"
#include "system_properties.h"
#include "trust_store.h"
#include "sensors.h"

static std::shared_ptr<jnivm::Object> invokeProxy(jnivm::ENV* env, InterfaceProxy* proxy, const char* interface, const char* name,
                        const char* signature, std::shared_ptr<jnivm::Array<jnivm::Object>> args = nullptr) {
    if (!proxy) { javaError(env, "java/lang/IllegalArgumentException", "invalid interface proxy"); return nullptr; }
    std::lock_guard<std::recursive_mutex> lock(proxy->mutex);
    if (proxy->unity_owner) return invokeScriptProxy(env, proxy, name, args);
    if (!proxy->delegate) return nullptr;
    auto type = env->GetClass(interface);
    auto jni = env->GetJNIEnv();
    if (jni->PushLocalFrame(16)) _exit(91);
    auto cl = reinterpret_cast<jclass>(type.get());
    auto id = jni->GetMethodID(cl, name, signature);
    {
        std::lock_guard<std::mutex> reflection_lock(reflection_mutex);
        auto reflected = reinterpret_cast<jnivm::Method*>(id);
        if (reflected->clazz.expired()) reflected->clazz = env->GetClass("java/lang/reflect/Method");
        reflected_declarations[reflected] = {type, 1 | 1024};
    }
    auto method = jni->ToReflectedMethod(cl, id, JNI_FALSE);
    if (!method) _exit(91);
    auto arguments = jnivm::JNITypes<std::shared_ptr<jnivm::Array<jnivm::Object>>>::ToJNIType(env, args);
    using Invoke = jobject (*)(JNIEnv*, jclass, jlong, jclass, jobject, jobjectArray);
    auto result = registeredNative<Invoke>("bitter/jnibridge/JNIBridge", "invoke", "(JLjava/lang/Class;Ljava/lang/reflect/Method;[Ljava/lang/Object;)Ljava/lang/Object;")(
        jni, reinterpret_cast<jclass>(env->GetClass("bitter/jnibridge/JNIBridge").get()), proxy->delegate,
        cl, method, reinterpret_cast<jobjectArray>(arguments));
    auto returned = jni->ExceptionCheck() ? nullptr : jnivm::JNITypes<std::shared_ptr<jnivm::Object>>::JNICast(env, result);
    jni->PopLocalFrame(nullptr);
    return returned;
}

static void runRunnable(const std::shared_ptr<Runnable>& runnable) {
    auto jni = vm->GetJNIEnv();
    if (jni->PushLocalFrame(32)) _exit(91);
    auto object = reinterpret_cast<jobject>(static_cast<jnivm::Object*>(runnable.get()));
    auto type = jni->GetObjectClass(object);
    auto run = jni->GetMethodID(type, "run", "()V");
    jni->CallVoidMethod(object, run);
    jni->DeleteLocalRef(type);
    if (jni->ExceptionCheck()) { jni->ExceptionDescribe(); _exit(91); }
    jni->PopLocalFrame(nullptr);
}

#include "interface_proxies.h"
#include "handler.h"
#include "app_shortcuts.h"
#include "app_updater.h"
#include "social_auth.h"
#include "game_services.h"
#include "billing.h"
#include "task_services.h"
#include "display.h"
#include "window.h"
#include "android_build.h"
#include "power.h"
#include "int_buffer.h"
#include "bitmap_cursor.h"
#include "audio.h"
#include "media_router.h"
#include "fmod_audio.h"

#include "asset_packs.h"
#include "package_info.h"
#include "content_resolver.h"

static void setThreadPriority(jnivm::ENV* env, jint tid, jint priority) {
    if (tid < 0 || priority < -20 || priority > 19) {
        javaError(env, "java/lang/IllegalArgumentException", "invalid thread or priority"); return;
    }
    if (tid && access(("/proc/self/task/" + std::to_string(tid)).c_str(), F_OK)) {
        javaError(env, "java/lang/SecurityException", "thread is outside this runtime"); return;
    }
    if (setpriority(PRIO_PROCESS, tid, priority)) {
        const int error = errno;
        javaError(env, error == EACCES || error == EPERM ? "java/lang/SecurityException" : "java/lang/IllegalArgumentException", std::strerror(error));
    }
    std::fprintf(stderr, "Process.setThreadPriority tid=%d priority=%d\n", tid, priority);
}

static std::shared_ptr<File> appDirectory(jnivm::ENV* env, const char* category, std::shared_ptr<jnivm::String> type = nullptr) {
    const char* home = getenv("HOME");
    if (!home || *home != '/') { std::fprintf(stderr, "Missing absolute save root\n"); _exit(91); }
    std::string path = std::string(home) + "/" + category;
    auto create = [](const std::string& path) {
        if (mkdir(path.c_str(), 0700) && errno != EEXIST) return false;
        struct stat status{};
        return stat(path.c_str(), &status) == 0 && S_ISDIR(status.st_mode);
    };
    if (!create(path)) return nullptr;
    if (type) {
        const std::string name = *type;
        if (name.empty() || name == "." || name == ".." || name.find('/') != std::string::npos || name.find('\0') != std::string::npos) {
            javaError(env, "java/lang/IllegalArgumentException", "invalid external file category"); return nullptr;
        }
        path += "/" + name;
        if (!create(path)) return nullptr;
    }
    auto result = std::make_shared<File>();
    result->clazz = env->GetClass("java/io/File");
    result->path = std::move(path);
    std::fprintf(stderr, "Application %s directory: %s\n", category, result->path.c_str());
    return result;
}

static jint readBytes(jnivm::ENV* env, InputStream* stream, std::shared_ptr<jnivm::Array<jbyte>> bytes, jint offset, jint length) {
    if (!bytes) { javaError(env, "java/lang/NullPointerException", "null read buffer"); return -1; }
    if (offset < 0 || length < 0 || offset > bytes->getSize() || length > bytes->getSize() - offset) {
        javaError(env, "java/lang/IndexOutOfBoundsException", "read buffer bounds"); return -1;
    }
    if (length == 0) return 0;
    ssize_t count;
    do { count = ::read(stream->fd, bytes->getArray() + offset, length); } while (count < 0 && errno == EINTR);
    const int error = errno;
    if (count < 0) javaError(env, "java/io/IOException", std::strerror(error));
    std::fprintf(stderr, "Asset InputStream.read bytes=%zd\n", count);
    return count > 0 ? static_cast<jint>(count) : -1;
}

static std::shared_ptr<InputStream> openAsset(jnivm::ENV* env, AssetManager* manager, std::shared_ptr<jnivm::String> name) {
    if (!name) { javaError(env, "java/lang/NullPointerException", "null asset name"); return nullptr; }
    std::string relative = *name;
    if (relative.empty() || relative.front() == '/' || relative.find('\0') != std::string::npos ||
        ("/" + relative + "/").find("/../") != std::string::npos) {
        javaError(env, "java/io/FileNotFoundException", "invalid asset path"); return nullptr;
    }
    auto stream = std::make_shared<InputStream>();
    stream->fd = ::open((manager->root + "/" + relative).c_str(), O_RDONLY | O_CLOEXEC);
    const int error = errno;
    std::fprintf(stderr, "AssetManager.open %s fd=%d\n", relative.c_str(), stream->fd);
    if (stream->fd < 0) { javaError(env, "java/io/FileNotFoundException", relative + ": " + std::strerror(error)); return nullptr; }
    stream->clazz = env->GetClass("java/io/InputStream");
    return stream;
}

static std::shared_ptr<jnivm::Class> lookupClass(jnivm::ENV* env, const std::shared_ptr<jnivm::String>& name) {
    std::string text = *name;
    std::replace(text.begin(), text.end(), '.', '/');
    auto found = env->GetVM()->classes.find(text);
    if (found == env->GetVM()->classes.end()) { std::fprintf(stderr, "UNIMPLEMENTED Java class: %s\n", text.c_str()); _exit(91); }
    return found->second;
}

static std::shared_ptr<jnivm::Array<jbyte>> utf8Bytes(jnivm::ENV* env, jnivm::String* text) {
    auto jni = env->GetJNIEnv();
    auto value = reinterpret_cast<jstring>(text);
    std::vector<jchar> units(jni->GetStringLength(value));
    jni->GetStringRegion(value, 0, static_cast<jsize>(units.size()), units.data());
    std::vector<jbyte> bytes;
    for (size_t i = 0; i < units.size(); ++i) {
        uint32_t point = units[i];
        if (point >= 0xd800 && point <= 0xdbff && i + 1 < units.size() && units[i + 1] >= 0xdc00 && units[i + 1] <= 0xdfff)
            point = 0x10000 + ((point - 0xd800) << 10) + (units[++i] - 0xdc00);
        else if (point >= 0xd800 && point <= 0xdfff) point = '?';
        if (point < 0x80) bytes.push_back(static_cast<jbyte>(point));
        else {
            const unsigned count = point < 0x800 ? 2 : point < 0x10000 ? 3 : 4;
            bytes.push_back(static_cast<jbyte>((count == 2 ? 0xc0 : count == 3 ? 0xe0 : 0xf0) | (point >> ((count - 1) * 6))));
            for (unsigned shift = (count - 1) * 6; shift > 0; shift -= 6)
                bytes.push_back(static_cast<jbyte>(0x80 | ((point >> (shift - 6)) & 0x3f)));
        }
    }
    return std::make_shared<jnivm::Array<jbyte>>(bytes);
}

extern "C" void* dave_string_from_utf8(const void*, size_t, const jchar**, size_t*);
extern "C" void dave_string_destroy(void*);
static std::shared_ptr<jnivm::String> stringFromBytes(jnivm::ENV* env, std::shared_ptr<jnivm::Array<jbyte>> bytes, std::shared_ptr<jnivm::String> charset) {
    if (!bytes || !charset) { javaError(env, "java/lang/NullPointerException", "null String bytes or charset"); return nullptr; }
    std::string encoding = *charset;
    for (auto& c : encoding) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    if (encoding != "UTF-8" && encoding != "UTF8") { javaError(env, "java/io/UnsupportedEncodingException", *charset); return nullptr; }
    const jchar* units = nullptr;
    size_t count = 0;
    std::unique_ptr<void, void (*)(void*)> decoded(dave_string_from_utf8(bytes->getArray(), bytes->getSize(), &units, &count), dave_string_destroy);
    if (!decoded) { javaError(env, "java/lang/OutOfMemoryError", "cannot decode UTF-8 String"); return nullptr; }
    auto jni = env->GetJNIEnv();
    auto text = jni->NewString(units, static_cast<jsize>(count));
    auto result = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env, text);
    jni->DeleteLocalRef(text);
    if (std::getenv("DAVE_ADAPTER_TRACE"))
    std::fprintf(stderr, "String bytes charset=%s bytes=%d units=%zu\n", charset->c_str(), bytes->getSize(), count);
    return result;
}

#include "shared_preferences.h"
#include "frame_callbacks.h"
#include "video_surface.h"
#include "cloud_services.h"
#include "input.h"
#include "input_events.h"
#include "vibrator.h"
#include "android_log.h"
#include "lofelt_haptics.h"
#include "configuration.h"
#include "uri.h"

template<class T> static T require(T value, JNIEnv* env, jclass cl, const char* name, const char* signature) {
    if (!value) {
        auto c = jnivm::JNITypes<std::shared_ptr<jnivm::Class>>::JNICast(jnivm::ENV::FromJNIEnv(env), cl);
        std::fprintf(stderr, "UNIMPLEMENTED Java member: %s.%s %s\n", c ? c->nativeprefix.c_str() : "<null class>", name, signature);
        if (c) for (const auto& method : c->methods)
            std::fprintf(stderr, "Available method %s %s static=%d native=%p\n", method->name.c_str(), method->signature.c_str(), method->_static, method->native);
        _exit(91);
    }
    return value;
}

extern "C" void *dave_jni_vm() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    struct sigaction action{};
    action.sa_flags = SA_SIGINFO;
    action.sa_sigaction = [](int signal, siginfo_t* info, void* raw) {
        auto* context = static_cast<ucontext_t*>(raw);
        Dl_info symbol{};
        dladdr(reinterpret_cast<void*>(context->uc_mcontext.pc), &symbol);
        dprintf(2, "Android runtime fault signal=%d addr=%p pc=%llx lr=%llx native=%s+%llx\n", signal, info->si_addr,
            context->uc_mcontext.pc, context->uc_mcontext.regs[30], symbol.dli_fname ? symbol.dli_fname : "guest",
            context->uc_mcontext.pc - reinterpret_cast<uintptr_t>(symbol.dli_fbase));
        _exit(128 + signal);
    };
    sigemptyset(&action.sa_mask);
    sigaction(SIGSEGV, &action, nullptr);
    vm = new jnivm::VM(true, true);
    auto table = jnivm::VM::GetNativeInterfaceTemplate<true>();
    original_from_reflected_method = table.FromReflectedMethod;
    original_to_reflected_method = table.ToReflectedMethod;
    method_id = table.GetMethodID;
    static_method_id = table.GetStaticMethodID;
    field_id = table.GetFieldID;
    static_field_id = table.GetStaticFieldID;
    auto trace = [](JNINativeInterface& t) {
        hookConstructorReflection(t);
        t.GetDirectBufferAddress = &directBufferAddress;
        t.GetDirectBufferCapacity = &directBufferCapacity;
        t.GetMethodID = [](JNIEnv* e, jclass c, const char* n, const char* s) { return require(method_id(e,c,n,s),e,c,n,s); };
        t.GetStaticMethodID = [](JNIEnv* e, jclass c, const char* n, const char* s) { return require(static_method_id(e,c,n,s),e,c,n,s); };
        t.GetFieldID = [](JNIEnv* e, jclass c, const char* n, const char* s) { return require(field_id(e,c,n,s),e,c,n,s); };
        t.GetStaticFieldID = [](JNIEnv* e, jclass c, const char* n, const char* s) { return require(static_field_id(e,c,n,s),e,c,n,s); };
    };
    vm->AddHook(trace);
    vm->initialize();
    auto env = vm->GetEnv();
    ui_jobs.bind();
    const char* classes[] = {
        "bitter/jnibridge/JNIBridge",
        "com/unity3d/player/NativeLoader",
        "com/unity3d/player/UnityPlayer", "com/unity3d/player/UnityPlayerForActivityOrService",
        "com/unity3d/player/UnityPlayerForGameActivity", "com/unity3d/player/GoogleARCoreApi",
        "com/unity3d/player/Camera2Wrapper", "com/unity3d/player/HFPStatus",
        "com/unity3d/player/AudioVolumeHandler", "com/unity3d/player/UnityAccessibilityDelegate",
        "com/unity3d/player/UnityCoreAssetPacksStatusCallbacks", "com/unity3d/player/OrientationLockListener",
        "com/unity3d/player/SoftInputProvider", "java/lang/ClassLoader", "android/content/Context", "android/app/Activity",
        "android/media/AudioManager$OnAudioFocusChangeListener"
    };
    for (auto name : classes) env->GetClass(name);
    auto make = [&](const char *name) { auto object = std::make_shared<jnivm::Object>(); object->clazz = env->GetClass(name); return object; };
    env->GetClass("java/nio/Buffer")->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object")}; };
    for (const char* type : {"java/nio/ByteBuffer", "java/nio/CharBuffer", "java/nio/ShortBuffer", "java/nio/IntBuffer", "java/nio/LongBuffer", "java/nio/FloatBuffer", "java/nio/DoubleBuffer"})
        env->GetClass(type)->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/nio/Buffer")}; };
    env->GetClass<ClassLoader>("java/lang/ClassLoader");
    loader = std::make_shared<ClassLoader>();
    loader->clazz = env->GetClass("java/lang/ClassLoader");
    env->GetClass<Context>("android/content/Context");
    env->GetClass("android/content/Context")->HookInstanceFunction(env.get(), "getSystemService", [](std::shared_ptr<jnivm::String> name) -> std::shared_ptr<jnivm::Object> {
        if (!name) return nullptr;
        auto found = system_services.find(*name);
        return found == system_services.end() ? nullptr : found->second;
    });
    env->GetClass<ContextWrapper>("android/content/ContextWrapper")->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("android/content/Context")}; };
    env->GetClass<ContextThemeWrapper>("android/view/ContextThemeWrapper")->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("android/content/ContextWrapper")}; };
    env->GetClass("android/content/Context")->HookGetterFunction(env.get(), "MODE_PRIVATE", []() -> jint { return 0; });
    env->GetClass<Activity>("android/app/Activity");
    activity = std::make_shared<Activity>();
    std::static_pointer_cast<Activity>(activity)->requested_orientation = unity_activity_orientation;
    activity->clazz = env->GetClass("android/app/Activity");
    auto player_class = env->GetClass<UnityPlayer>("com/unity3d/player/UnityPlayer");
    unity_current_activity = std::static_pointer_cast<Activity>(activity);
    unity_current_context = unity_current_activity;
    player_class->HookGetterFunction(env.get(), "currentActivity", [] { return std::atomic_load(&unity_current_activity); });
    player_class->HookSetterFunction(env.get(), "currentActivity", [](std::shared_ptr<Activity> value) { std::atomic_store(&unity_current_activity, std::move(value)); });
    player_class->HookGetterFunction(env.get(), "currentContext", [] { return std::atomic_load(&unity_current_context); });
    player_class->HookSetterFunction(env.get(), "currentContext", [](std::shared_ptr<Context> value) { std::atomic_store(&unity_current_context, std::move(value)); });
    for (const char* type : {"java/lang/Class", "android/content/Context", "com/unity3d/player/UnityPlayer"})
        env->GetClass(type)->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object")}; };
    env->GetClass<Runnable>("java/lang/Runnable");
    player = std::make_shared<UnityPlayer>();
    player->clazz = env->GetClass("com/unity3d/player/UnityPlayerForActivityOrService");
    env->GetClass("com/unity3d/player/UnityPlayerForActivityOrService")->HookInstanceFunction(env.get(), "hideSoftInput", [] {
        // showSoftInput remains unsupported; original hideSoftInput returns when mSoftInput is null.
        std::fprintf(stderr, "Unity hideSoftInput: no active keyboard\n");
    });
    player_class->HookInstanceFunction(env.get(), "getKeyboardLayout", []() -> std::shared_ptr<jnivm::String> {
        std::fprintf(stderr, "Keyboard layout: no Android input method active\n");
        return nullptr;
    });
    player_class->HookInstanceFunction(env.get(), "executeMainThreadJobs", [](UnityPlayer* self) { self->jobs.drain(); });
    player_class->HookInstanceFunction(env.get(), "startActivityIndicator", [](jint style) {
        std::fprintf(stderr, "Unity activity indicator request style=%d\n", style);
        ui_jobs.post([style] {
            // Original AbstractC0028c.a ignores styles outside [0, 4).
            if (style < 0 || style >= 4) return;
            std::fprintf(stderr, "UNIMPLEMENTED visible Android activity indicator style=%d\n", style);
            _exit(91);
        });
    });
    player_class->HookInstanceFunction(env.get(), "stopActivityIndicator", [] {
        ui_jobs.post([] { std::fprintf(stderr, "Unity activity indicator stopped (inactive)\n"); });
    });
    // The original APK has no unity.arcore-enable metadata; Unity takes this return path.
    player_class->HookInstanceFunction(env.get(), "initializeGoogleAr", []() -> jboolean { return JNI_FALSE; });
    // Linux has no Android GameManager service; Unity treats its absence as unsupported.
    player_class->HookInstanceFunction(env.get(), "shouldSetGameState", []() -> jboolean { return JNI_FALSE; });
    // Frontend process launches have no Android calling package; Unity's UaaL check returns false.
    player_class->HookInstanceFunction(env.get(), "isUaaLUseCase", []() -> jboolean { return JNI_FALSE; });
    player_class->HookInstanceFunction(env.get(), "toggleGyroscopeSensor", &toggleGyroscopeSensor);
    player_class->HookInstanceFunction(env.get(), "loadLibrary", [](std::shared_ptr<jnivm::String> name) -> jboolean {
        if (!name || name->empty() || name->find('/') != std::string::npos || name->find('\0') != std::string::npos) return JNI_FALSE;
        const std::string path = *application_info->nativeLibraryDir + "/lib" + *name + ".so";
        struct stat status{};
        if (stat(path.c_str(), &status) || !S_ISREG(status.st_mode) || access(path.c_str(), R_OK)) {
            std::fprintf(stderr, "Unity loadLibrary %s: absent, returning false\n", name->c_str());
            return JNI_FALSE;
        }
        std::fprintf(stderr, "UNIMPLEMENTED Java native plugin load: %s\n", path.c_str());
        _exit(91);
    });
    player_class->HookInstanceFunction(env.get(), "hidePreservedContent", [] {
        // The SDL surface has no Android pause/resume snapshot overlay.
        ui_jobs.post([] { std::fprintf(stderr, "Unity preserved content: no overlay\n"); });
    });
    player_class->HookInstanceFunction(env.get(), "addPhoneCallListener", [] {
        // Handheld firmware has no telephony service or phone-call events.
        std::fprintf(stderr, "Unity phone-call listener: telephony unavailable\n");
    });
    player_class->HookInstanceFunction(env.get(), "invokeOnMainThread", [](jnivm::ENV* e, UnityPlayer* self, std::shared_ptr<Runnable> runnable) {
        if (!runnable) { javaError(e, "java/lang/NullPointerException", "null runnable"); return; }
        self->jobs.invoke([runnable] { runRunnable(runnable); });
    });
    env->GetClass("android/app/Activity")->HookInstanceFunction(env.get(), "runOnUiThread", [](jnivm::ENV* e, jnivm::Object*, std::shared_ptr<Runnable> runnable) {
        if (!runnable) { javaError(e, "java/lang/NullPointerException", "null runnable"); return; }
        ui_jobs.invoke([runnable] { runRunnable(runnable); });
    });
    env->GetClass("com/unity3d/player/UnityPlayerForActivityOrService")->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("com/unity3d/player/UnityPlayer")}; };
    env->GetClass<Surface>("android/view/Surface");
    env->GetClass("android/app/Activity")->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("android/view/ContextThemeWrapper")}; };
    auto integer = env->GetClass<Integer>("java/lang/Integer");
    integer->HookInstanceFunction(env.get(), "intValue", [](Integer* self) { return self->value; });
    auto proxy_class = env->GetClass<InterfaceProxy>("com/portmaster/runtime/AudioFocusProxy");
    proxy_class->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{
        e->GetClass("java/lang/reflect/Proxy"), e->GetClass("android/media/AudioManager$OnAudioFocusChangeListener")}; };
    auto runnable_proxy = env->GetClass<RunnableProxy>("com/portmaster/runtime/RunnableProxy");
    runnable_proxy->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{
        e->GetClass("java/lang/reflect/Proxy"), e->GetClass("java/lang/Runnable")}; };
    auto system_ui_proxy = env->GetClass<SystemUiProxy>("com/portmaster/runtime/SystemUiProxy");
    system_ui_proxy->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{
        e->GetClass("java/lang/reflect/Proxy"), e->GetClass("android/view/View$OnSystemUiVisibilityChangeListener")}; };
    env->GetClass<SystemUiRunnableProxy>("com/portmaster/runtime/SystemUiRunnableProxy")->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{
        e->GetClass("java/lang/reflect/Proxy"), e->GetClass("android/view/View$OnSystemUiVisibilityChangeListener"), e->GetClass("java/lang/Runnable")}; };
    env->GetClass<LayoutProxy>("com/portmaster/runtime/LayoutProxy")->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{
        e->GetClass("java/lang/reflect/Proxy"), e->GetClass("android/view/View$OnLayoutChangeListener")}; };
    env->GetClass<DisplayProxy>("com/portmaster/runtime/DisplayProxy")->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{
        e->GetClass("java/lang/reflect/Proxy"), e->GetClass("android/hardware/display/DisplayManager$DisplayListener")}; };
    env->GetClass<InputDeviceProxy>("com/portmaster/runtime/InputDeviceProxy")->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{
        e->GetClass("java/lang/reflect/Proxy"), e->GetClass("android/hardware/input/InputManager$InputDeviceListener")}; };
    env->GetClass("java/lang/Runnable")->HookInstanceFunction(env.get(), "run", [](jnivm::ENV* e, jnivm::Object* self) {
        invokeProxy(e, dynamic_cast<InterfaceProxy*>(self), "java/lang/Runnable", "run", "()V");
    });
    env->GetClass("java/lang/reflect/Proxy");
    auto bridge = env->GetClass("bitter/jnibridge/JNIBridge");
    auto proxy_factory = [](jnivm::ENV* e, jlong delegate, std::shared_ptr<jnivm::Array<jnivm::Class>> types) -> std::shared_ptr<jnivm::Object> {
        if (types && types->getSize() == 2 && (*types)[0] && (*types)[1]) {
            const auto& first = (*types)[0]->nativeprefix;
            const auto& second = (*types)[1]->nativeprefix;
            if ((first == "android/os/Handler$Callback" && second == "android/view/Choreographer$FrameCallback") ||
                (second == "android/os/Handler$Callback" && first == "android/view/Choreographer$FrameCallback")) {
                auto proxy = std::make_shared<FrameHandlerProxy>();
                proxy->clazz = e->GetClass("com/portmaster/runtime/FrameHandlerProxy");
                proxy->delegate = delegate;
                return proxy;
            }
        }
        const bool combined = types && types->getSize() == 2 && (*types)[0] && (*types)[1] &&
            (*types)[0]->nativeprefix == "android/view/View$OnSystemUiVisibilityChangeListener" && (*types)[1]->nativeprefix == "java/lang/Runnable";
        std::shared_ptr<jnivm::Class> type = types && (types->getSize() == 1 || combined) ? static_cast<std::shared_ptr<jnivm::Class>>((*types)[0]) : nullptr;
        auto registered = type ? interface_proxy_factories.find(type->nativeprefix) : interface_proxy_factories.end();
        if (!combined && registered != interface_proxy_factories.end()) {
            auto proxy = registered->second(e);
            proxy->delegate = delegate;
            std::fprintf(stderr, "Created %s proxy delegate=%llx\n", type->nativeprefix.c_str(), static_cast<unsigned long long>(delegate));
            return proxy;
        }
        if (!type || (type->nativeprefix != "android/media/AudioManager$OnAudioFocusChangeListener" && type->nativeprefix != "java/lang/Runnable" && type->nativeprefix != "android/view/View$OnSystemUiVisibilityChangeListener" && type->nativeprefix != "android/view/View$OnLayoutChangeListener" && type->nativeprefix != "android/hardware/display/DisplayManager$DisplayListener" && type->nativeprefix != "android/hardware/input/InputManager$InputDeviceListener" && type->nativeprefix != "com/voxelbusters/essentialkit/appshortcuts/IAppShortcutClickListener")) {
            std::fprintf(stderr, "UNIMPLEMENTED proxy interface: count=%d\n", types ? types->getSize() : -1);
            if (types) for (jint i = 0; i < types->getSize(); ++i) {
                std::shared_ptr<jnivm::Class> item = (*types)[i];
                std::fprintf(stderr, "  interface[%d]=%s\n", i, item ? item->nativeprefix.c_str() : "null");
            }
            _exit(91);
        }
        const bool runnable = type->nativeprefix == "java/lang/Runnable";
        const bool system_ui = type->nativeprefix == "android/view/View$OnSystemUiVisibilityChangeListener";
        const bool layout = type->nativeprefix == "android/view/View$OnLayoutChangeListener";
        const bool display = type->nativeprefix == "android/hardware/display/DisplayManager$DisplayListener";
        const bool input = type->nativeprefix == "android/hardware/input/InputManager$InputDeviceListener";
        const bool shortcut = type->nativeprefix == "com/voxelbusters/essentialkit/appshortcuts/IAppShortcutClickListener";
        std::shared_ptr<InterfaceProxy> proxy;
        if (combined) proxy = std::make_shared<SystemUiRunnableProxy>();
        else if (runnable) proxy = std::make_shared<RunnableProxy>();
        else if (system_ui) proxy = std::make_shared<SystemUiProxy>();
        else if (layout) proxy = std::make_shared<LayoutProxy>();
        else if (display) proxy = std::make_shared<DisplayProxy>();
        else if (input) proxy = std::make_shared<InputDeviceProxy>();
        else if (shortcut) proxy = std::make_shared<AppShortcutClickProxy>();
        else proxy = std::make_shared<InterfaceProxy>();
        proxy->clazz = e->GetClass(combined ? "com/portmaster/runtime/SystemUiRunnableProxy" : runnable ? "com/portmaster/runtime/RunnableProxy" : system_ui ? "com/portmaster/runtime/SystemUiProxy" : layout ? "com/portmaster/runtime/LayoutProxy" : display ? "com/portmaster/runtime/DisplayProxy" : input ? "com/portmaster/runtime/InputDeviceProxy" : shortcut ? "com/portmaster/runtime/AppShortcutClickProxy" : "com/portmaster/runtime/AudioFocusProxy");
        proxy->delegate = delegate;
        std::fprintf(stderr, "Created %s%s proxy delegate=%llx\n", type->nativeprefix.c_str(), combined ? "+java/lang/Runnable" : "", static_cast<unsigned long long>(delegate));
        return proxy;
    };
    registerScriptProxies(env.get(), proxy_factory);
    bridge->Hook(env.get(), "newInterfaceProxy", std::move(proxy_factory));
    bridge->Hook(env.get(), "disableInterfaceProxy", [](std::shared_ptr<jnivm::Object> object) {
        if (!object) return;
        auto proxy = std::dynamic_pointer_cast<InterfaceProxy>(object);
        if (!proxy) { std::fprintf(stderr, "Invalid interface proxy disable\n"); _exit(91); }
        std::lock_guard<std::recursive_mutex> lock(proxy->mutex);
        if (proxy->unity_owner) { std::fprintf(stderr, "Invalid legacy disable of Unity scripting proxy\n"); _exit(91); }
        proxy->delegate = 0;
    });
    env->GetClass("android/media/AudioManager$OnAudioFocusChangeListener")->HookInstanceFunction(env.get(), "onAudioFocusChange", [](jnivm::ENV* e, jnivm::Object* object, jint change) {
        auto proxy = dynamic_cast<InterfaceProxy*>(object);
        auto value = std::make_shared<Integer>();
        value->value = change;
        value->clazz = e->GetClass("java/lang/Integer");
        auto args = std::make_shared<jnivm::Array<jnivm::Object>>(1);
        (*args)[0] = value;
        invokeProxy(e, proxy, "android/media/AudioManager$OnAudioFocusChangeListener", "onAudioFocusChange", "(I)V", args);
    });
    env->GetClass("java/lang/ClassLoader")->HookInstanceFunction(env.get(), "loadClass", [](jnivm::ENV* e, jnivm::Object*, std::shared_ptr<jnivm::String> name) -> std::shared_ptr<jnivm::Class> {
        return lookupClass(e, name);
    });
    env->GetClass("java/lang/Class")->Hook(env.get(), "forName", [](jnivm::ENV* e, std::shared_ptr<jnivm::String> name, jboolean, std::shared_ptr<ClassLoader>) -> std::shared_ptr<jnivm::Class> { return lookupClass(e, name); });
    for (const char* name : {"android/content/Context", "java/lang/Class"}) {
        env->GetClass(name)->HookInstanceFunction(env.get(), "getClassLoader", [](jnivm::ENV*, jnivm::Object*) -> std::shared_ptr<ClassLoader> { return loader; });
    }
    auto builder = env->GetClass<StringBuilder>("java/lang/StringBuilder");
    env->GetClass("java/lang/String")->Hook(env.get(), "<init>", &stringFromBytes);
    env->GetClass("java/lang/String")->Hook(env.get(), "<init>", [] { return std::make_shared<jnivm::String>(""); });
    env->GetClass("java/lang/String")->HookInstanceFunction(env.get(), "equals", [](jnivm::String* self, std::shared_ptr<jnivm::Object> other) -> jboolean {
        auto value = std::dynamic_pointer_cast<jnivm::String>(other);
        return value && static_cast<std::string>(*self) == static_cast<std::string>(*value);
    });
    env->GetClass("java/lang/String")->HookInstanceFunction(env.get(), "length", [](jnivm::ENV* e, jnivm::String* self) -> jint {
        return e->GetJNIEnv()->GetStringLength(reinterpret_cast<jstring>(self));
    });
    env->GetClass("java/lang/String")->HookInstanceFunction(env.get(), "isEmpty", [](jnivm::String* self) -> jboolean { return self->empty(); });
    env->GetClass("java/lang/String")->HookInstanceFunction(env.get(), "charAt", [](jnivm::ENV* e, jnivm::String* self, jint index) -> jchar {
        auto jni = e->GetJNIEnv();
        auto value = reinterpret_cast<jstring>(self);
        if (index < 0 || index >= jni->GetStringLength(value)) { javaError(e, "java/lang/StringIndexOutOfBoundsException", "string index"); return 0; }
        jchar unit;
        jni->GetStringRegion(value, index, 1, &unit);
        return unit;
    });
    env->GetClass("java/lang/String")->HookInstanceFunction(env.get(), "getBytes", [](jnivm::ENV* e, jnivm::String* self, std::shared_ptr<jnivm::String> charset) -> std::shared_ptr<jnivm::Array<jbyte>> {
        if (!charset) { javaError(e, "java/lang/NullPointerException", "null charset"); return nullptr; }
        if (*charset != "UTF-8" && *charset != "utf-8") { javaError(e, "java/io/UnsupportedEncodingException", *charset); return nullptr; }
        return utf8Bytes(e, self);
    });
    builder->Hook(env.get(), "<init>", []() { return std::make_shared<StringBuilder>(); });
    builder->HookInstanceFunction(env.get(), "append", [](jnivm::ENV*, StringBuilder* self, std::shared_ptr<jnivm::String> value) {
        self->text += value ? static_cast<std::string>(*value) : "null";
        return std::static_pointer_cast<StringBuilder>(self->shared_from_this());
    });
    builder->HookInstanceFunction(env.get(), "toString", [](jnivm::ENV*, StringBuilder* self) { return std::make_shared<jnivm::String>(self->text); });
    auto intent_class = env->GetClass<Intent>("android/content/Intent");
    env->GetClass<Uri>("android/net/Uri");
    env->GetClass<Bundle>("android/os/Bundle");
    intent = std::make_shared<Intent>();
    intent->clazz = intent_class;
    env->GetClass("android/app/Activity")->HookInstanceFunction(env.get(), "getIntent", []() { return intent; });
    intent_class->HookInstanceFunction(env.get(), "getStringExtra", [](std::shared_ptr<jnivm::String>) -> std::shared_ptr<jnivm::String> { return nullptr; });
    intent_class->HookInstanceFunction(env.get(), "getBooleanExtra", [](std::shared_ptr<jnivm::String>, jboolean fallback) { return fallback; });
    intent_class->HookInstanceFunction(env.get(), "getExtras", []() -> std::shared_ptr<Bundle> { return nullptr; });
    intent_class->HookInstanceFunction(env.get(), "getData", [](Intent* self) { return self->data; });
    intent_class->HookInstanceFunction(env.get(), "getDataString", [](Intent* self) -> std::shared_ptr<jnivm::String> { return self->data ? self->data->encoded : nullptr; });
    player_class->HookInstanceFunction(env.get(), "getLaunchURL", []() -> std::shared_ptr<jnivm::String> { return intent->data ? intent->data->encoded : nullptr; });
    intent_class->HookInstanceFunction(env.get(), "getAction", []() { return std::make_shared<jnivm::String>("android.intent.action.MAIN"); });
    env->GetClass<AssetManager>("android/content/res/AssetManager");
    assets = std::make_shared<AssetManager>();
    assets->clazz = env->GetClass("android/content/res/AssetManager");
    const char* asset_root = getenv("DAVE_ASSET_ROOT");
    if (!asset_root || *asset_root != '/') {
        std::fprintf(stderr, "Missing absolute asset root\n"); _exit(91);
    }
    assets->root = asset_root;
    if (apk_directory.empty()) apk_directory = assets->root.substr(0, assets->root.find_last_of('/'));
    env->GetClass("android/content/Context")->HookInstanceFunction(env.get(), "getAssets", []() { return assets; });
    auto package_path = []() {
        const std::string path = apk_directory + "/base.apk";
        if (access(path.c_str(), R_OK)) { std::fprintf(stderr, "Original base APK unavailable: %s\n", path.c_str()); _exit(91); }
        return std::make_shared<jnivm::String>(path);
    };
    env->GetClass("android/content/Context")->HookInstanceFunction(env.get(), "getPackageCodePath", +package_path);
    env->GetClass("android/content/Context")->HookInstanceFunction(env.get(), "getPackageResourcePath", +package_path);
    env->GetClass("android/content/Context")->HookInstanceFunction(env.get(), "getPackageName", []() { return std::make_shared<jnivm::String>("com.mintrocket.drmobile"); });
    auto app_info_class = env->GetClass<ApplicationInfo>("android/content/pm/ApplicationInfo");
    app_info_class->HookInstanceProperty(env.get(), "nativeLibraryDir", &ApplicationInfo::nativeLibraryDir);
    app_info_class->HookInstanceProperty(env.get(), "sourceDir", &ApplicationInfo::sourceDir);
    app_info_class->HookInstanceProperty(env.get(), "publicSourceDir", &ApplicationInfo::publicSourceDir);
    app_info_class->HookInstanceProperty(env.get(), "dataDir", &ApplicationInfo::dataDir);
    app_info_class->HookInstanceProperty(env.get(), "targetSdkVersion", &ApplicationInfo::targetSdkVersion);
    app_info_class->HookInstanceProperty(env.get(), "splitNames", &ApplicationInfo::splitNames);
    app_info_class->HookInstanceProperty(env.get(), "splitSourceDirs", &ApplicationInfo::splitSourceDirs);
    app_info_class->HookInstanceProperty(env.get(), "splitPublicSourceDirs", &ApplicationInfo::splitPublicSourceDirs);
    application_info = std::make_shared<ApplicationInfo>();
    application_info->clazz = app_info_class;
    application_info->sourceDir = package_path();
    application_info->publicSourceDir = application_info->sourceDir;
    const std::string native_path = assets->root.substr(0, assets->root.find_last_of('/')) + "/lib/arm64-v8a";
    const char* data_path = getenv("HOME");
    struct stat native_status{}, data_status{};
    if (stat(native_path.c_str(), &native_status) || !S_ISDIR(native_status.st_mode) ||
        !data_path || *data_path != '/' || stat(data_path, &data_status) || !S_ISDIR(data_status.st_mode)) {
        std::fprintf(stderr, "ApplicationInfo paths are unavailable\n"); _exit(91);
    }
    application_info->nativeLibraryDir = std::make_shared<jnivm::String>(native_path);
    application_info->dataDir = std::make_shared<jnivm::String>(data_path);
    env->GetClass("java/lang/ClassLoader")->HookInstanceFunction(env.get(), "findLibrary", [](std::shared_ptr<jnivm::String> name) -> std::shared_ptr<jnivm::String> {
        if (!name || name->empty() || name->find('/') != std::string::npos || name->find('\0') != std::string::npos) return nullptr;
        const std::string path = *application_info->nativeLibraryDir + "/lib" + *name + ".so";
        struct stat status{};
        if (stat(path.c_str(), &status) || !S_ISREG(status.st_mode) || access(path.c_str(), R_OK)) return nullptr;
        std::fprintf(stderr, "ClassLoader.findLibrary %s -> %s\n", name->c_str(), path.c_str());
        return std::make_shared<jnivm::String>(path);
    });
    const auto split_count = static_cast<jsize>(sizeof(split_apks) / sizeof(split_apks[0]));
    application_info->splitNames = std::make_shared<jnivm::Array<jnivm::String>>(split_count);
    application_info->splitSourceDirs = std::make_shared<jnivm::Array<jnivm::String>>(split_count);
    application_info->splitPublicSourceDirs = application_info->splitSourceDirs;
    for (jsize i = 0; i < split_count; ++i) {
        const std::string path = apk_directory + "/" + split_apks[i].file;
        if (access(path.c_str(), R_OK)) { std::fprintf(stderr, "Original split APK unavailable: %s\n", path.c_str()); _exit(91); }
        (*application_info->splitNames)[i] = std::make_shared<jnivm::String>(split_apks[i].name);
        (*application_info->splitSourceDirs)[i] = std::make_shared<jnivm::String>(path);
    }
    env->GetClass("android/content/Context")->HookInstanceFunction(env.get(), "getApplicationInfo", []() { return application_info; });
    registerAssetPacks(env.get());
    registerPackageInfo(env.get());
    registerContentResolver(env.get());
    registerPreferences(env.get());
    registerReflection(env.get());
    registerSystemProperties(env.get());
    registerTrustStore(env.get());
    registerResources(env.get());
    registerHandler(env.get());
    registerFrameCallbacks(env.get());
    registerVideoSurfaceTypes(env.get());
    registerAppShortcuts(env.get());
    registerAppUpdater(env.get());
    registerSocialAuth(env.get());
    registerCloudServices(env.get());
    registerGameServices(env.get());
    registerBilling(env.get());
    registerTaskServices(env.get());
    registerDisplay(env.get());
    registerPower(env.get());
    registerIntBuffer(env.get());
    registerAudio(env.get());
    registerMediaRouter(env.get());
    registerFmodAudio(env.get());
    registerInput(env.get());
    registerInputEvents(env.get());
    registerSensors(env.get());
    registerVibrator(env.get());
    registerAndroidLog(env.get());
    registerLofeltHaptics(env.get());
    registerConfiguration(env.get());
    registerWindow(env.get());
    registerBitmapCursor(env.get());
    registerAndroidBuild(env.get());
    auto input = env->GetClass<InputStream>("java/io/InputStream");
    for (auto pair : {std::make_pair("java/lang/Exception", "java/lang/Throwable"),
                      std::make_pair("java/lang/Error", "java/lang/Throwable"),
                      std::make_pair("java/lang/VirtualMachineError", "java/lang/Error"),
                      std::make_pair("java/lang/OutOfMemoryError", "java/lang/VirtualMachineError"),
                      std::make_pair("java/io/IOException", "java/lang/Exception"),
                      std::make_pair("java/io/FileNotFoundException", "java/io/IOException"),
                      std::make_pair("java/io/UnsupportedEncodingException", "java/io/IOException"),
                      std::make_pair("android/content/pm/PackageManager$NameNotFoundException", "java/lang/Exception"),
                      std::make_pair("java/lang/RuntimeException", "java/lang/Exception"),
                      std::make_pair("java/util/NoSuchElementException", "java/lang/RuntimeException"),
                      std::make_pair("java/lang/NullPointerException", "java/lang/RuntimeException"),
                      std::make_pair("java/lang/IllegalArgumentException", "java/lang/RuntimeException"),
                      std::make_pair("java/lang/IllegalStateException", "java/lang/RuntimeException"),
                      std::make_pair("java/lang/UnsupportedOperationException", "java/lang/RuntimeException"),
                      std::make_pair("java/lang/ClassCastException", "java/lang/RuntimeException"),
                      std::make_pair("java/lang/SecurityException", "java/lang/RuntimeException"),
                      std::make_pair("java/lang/IndexOutOfBoundsException", "java/lang/RuntimeException")}) {
        env->GetClass(pair.first)->baseclasses = [parent = pair.second](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass(parent)}; };
    }
    env->GetClass("java/lang/StringIndexOutOfBoundsException")->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/IndexOutOfBoundsException")}; };
    auto process = env->GetClass("android/os/Process");
    process->Hook(env.get(), "myPid", []() -> jint { return getpid(); });
    process->Hook(env.get(), "myTid", []() -> jint { return syscall(SYS_gettid); });
    process->Hook(env.get(), "myUid", []() -> jint { return getuid(); });
    process->Hook(env.get(), "setThreadPriority", &setThreadPriority);
    process->Hook(env.get(), "setThreadPriority", [](jnivm::ENV* e, jint priority) { setThreadPriority(e, 0, priority); });
    process->Hook(env.get(), "getThreadPriority", [](jnivm::ENV* e, jint tid) -> jint {
        errno = 0;
        const int result = getpriority(PRIO_PROCESS, tid);
        if (errno) javaError(e, "java/lang/IllegalArgumentException", std::strerror(errno));
        return result;
    });
    auto file = env->GetClass<File>("java/io/File");
    registerUri(env.get());
    file->HookInstanceFunction(env.get(), "getPath", [](File* self) { return std::make_shared<jnivm::String>(self->path); });
    file->HookInstanceFunction(env.get(), "getParent", [](File* self) -> std::shared_ptr<jnivm::String> {
        auto position = self->path.find_last_of('/');
        if (position == std::string::npos || self->path == "/") return nullptr;
        return std::make_shared<jnivm::String>(self->path.substr(0, position ? position : 1));
    });
    file->HookInstanceFunction(env.get(), "getParentFile", [](jnivm::ENV* e, File* self) -> std::shared_ptr<File> {
        auto position = self->path.find_last_of('/');
        if (position == std::string::npos || self->path == "/") return nullptr;
        auto result = std::make_shared<File>();
        result->clazz = e->GetClass("java/io/File");
        result->path = self->path.substr(0, position ? position : 1);
        return result;
    });
    file->HookInstanceFunction(env.get(), "length", [](File* self) -> jlong {
        struct stat status{};
        return stat(self->path.c_str(), &status) || !S_ISREG(status.st_mode) ? 0 : status.st_size;
    });
    file->HookInstanceFunction(env.get(), "getName", [](File* self) { return std::make_shared<jnivm::String>(self->path.substr(self->path.find_last_of('/') + 1)); });
    file->HookInstanceFunction(env.get(), "getAbsolutePath", [](File* self) { return std::make_shared<jnivm::String>(self->path); });
    file->HookInstanceFunction(env.get(), "getCanonicalPath", [](jnivm::ENV* e, File* self) -> std::shared_ptr<jnivm::String> {
        char* path = realpath(self->path.c_str(), nullptr);
        if (!path) { javaError(e, "java/io/IOException", std::strerror(errno)); return nullptr; }
        auto result = std::make_shared<jnivm::String>(path);
        free(path);
        return result;
    });
    file->HookInstanceFunction(env.get(), "exists", [](File* self) -> jboolean { return access(self->path.c_str(), F_OK) == 0; });
    file->HookInstanceFunction(env.get(), "isDirectory", [](File* self) -> jboolean { struct stat status{}; return stat(self->path.c_str(), &status) == 0 && S_ISDIR(status.st_mode); });
    env->GetClass("android/content/Context")->HookInstanceFunction(env.get(), "getExternalFilesDir", [](jnivm::ENV* e, jnivm::Object*, std::shared_ptr<jnivm::String> type) { return appDirectory(e, "external-files", type); });
    env->GetClass("android/content/Context")->HookInstanceFunction(env.get(), "getFilesDir", [](jnivm::ENV* e, jnivm::Object*) { return appDirectory(e, "files"); });
    env->GetClass("android/content/Context")->HookInstanceFunction(env.get(), "getCacheDir", [](jnivm::ENV* e, jnivm::Object*) { return appDirectory(e, "cache"); });
    env->GetClass("android/content/Context")->HookInstanceFunction(env.get(), "getExternalCacheDir", [](jnivm::ENV* e, jnivm::Object*) { return appDirectory(e, "external-cache"); });
    env->GetClass("android/content/Context")->HookInstanceFunction(env.get(), "getObbDir", [](jnivm::ENV* e, jnivm::Object*) { return appDirectory(e, "obb"); });
    env->GetClass("android/content/Context")->HookInstanceFunction(env.get(), "getObbDirs", [](jnivm::ENV* e, jnivm::Object*) {
        auto result = std::make_shared<jnivm::Array<File>>(1);
        (*result)[0] = appDirectory(e, "obb");
        return result;
    });
    auto environment = env->GetClass("android/os/Environment");
    environment->HookGetterFunction(env.get(), "MEDIA_MOUNTED", []() { return std::make_shared<jnivm::String>("mounted"); });
    environment->HookGetterFunction(env.get(), "MEDIA_MOUNTED_READ_ONLY", []() { return std::make_shared<jnivm::String>("mounted_ro"); });
    environment->Hook(env.get(), "getExternalStorageDirectory", [](jnivm::ENV* e) {
        auto result = std::make_shared<File>();
        const char* home = getenv("HOME");
        if (!home || *home != '/') _exit(91);
        result->path = home;
        result->clazz = e->GetClass("java/io/File");
        return result;
    });
    environment->Hook(env.get(), "getExternalStorageState", []() {
        const char* home = getenv("HOME");
        struct statvfs storage{};
        const char* state = !home || statvfs(home, &storage) ? "unmounted" : storage.f_flag & ST_RDONLY ? "mounted_ro" : "mounted";
        return std::make_shared<jnivm::String>(state);
    });
    env->GetClass("android/content/res/AssetManager")->HookInstanceFunction(env.get(), "open", &openAsset);
    input->HookInstanceFunction(env.get(), "read", &readBytes);
    input->HookInstanceFunction(env.get(), "read", [](jnivm::ENV* e, InputStream* s, std::shared_ptr<jnivm::Array<jbyte>> bytes) { return readBytes(e, s, bytes, 0, bytes ? bytes->getSize() : 0); });
    input->HookInstanceFunction(env.get(), "read", [](jnivm::ENV* e, InputStream* s) -> jint {
        unsigned char byte;
        ssize_t count;
        do { count = ::read(s->fd, &byte, 1); } while (count < 0 && errno == EINTR);
        if (count < 0) javaError(e, "java/io/IOException", std::strerror(errno));
        return count == 1 ? byte : -1;
    });
    input->HookInstanceFunction(env.get(), "available", [](jnivm::ENV* e, InputStream* s) -> jint {
        struct stat info{};
        off_t position = lseek(s->fd, 0, SEEK_CUR);
        if (position < 0 || fstat(s->fd, &info)) { javaError(e, "java/io/IOException", std::strerror(errno)); return 0; }
        return static_cast<jint>(std::min<off_t>(INT_MAX, std::max<off_t>(0, info.st_size - position)));
    });
    input->HookInstanceFunction(env.get(), "close", [](InputStream* s) { if (s->fd >= 0) { ::close(s->fd); s->fd = -1; } });
    auto scanner = env->GetClass<Scanner>("java/util/Scanner");
    scanner->Hook(env.get(), "<init>", [](std::shared_ptr<InputStream> stream, std::shared_ptr<jnivm::String> charset) {
        if (!stream || !charset || (*charset != "UTF-8" && *charset != "utf-8")) { std::fprintf(stderr, "UNIMPLEMENTED Scanner input/charset\n"); _exit(91); }
        auto result = std::make_shared<Scanner>();
        result->stream = stream;
        return result;
    });
    scanner->HookInstanceFunction(env.get(), "useDelimiter", [](Scanner* self, std::shared_ptr<jnivm::String> delimiter) {
        if (!delimiter || *delimiter != "\\z") { std::fprintf(stderr, "UNIMPLEMENTED Scanner delimiter\n"); _exit(91); }
        self->delimiter = *delimiter;
        return std::static_pointer_cast<Scanner>(self->shared_from_this());
    });
    scanner->HookInstanceFunction(env.get(), "next", [](jnivm::ENV* e, Scanner* self) -> std::shared_ptr<jnivm::String> {
        if (self->delimiter != "\\z") { std::fprintf(stderr, "UNIMPLEMENTED Scanner token mode\n"); _exit(91); }
        if (self->consumed) { javaError(e, "java/util/NoSuchElementException", "scanner exhausted"); return nullptr; }
        std::string text;
        char buffer[4096];
        for (;;) {
            ssize_t count = ::read(self->stream->fd, buffer, sizeof(buffer));
            if (count < 0 && errno == EINTR) continue;
            if (count < 0) { javaError(e, "java/io/IOException", std::strerror(errno)); return nullptr; }
            if (!count) break;
            text.append(buffer, count);
            if (text.size() > 16 * 1024 * 1024) { std::fprintf(stderr, "Scanner diagnostic size limit\n"); _exit(91); }
        }
        self->consumed = true;
        if (text.empty()) { javaError(e, "java/util/NoSuchElementException", "scanner exhausted"); return nullptr; }
        std::fprintf(stderr, "Scanner read complete: %zu bytes\n", text.size());
        return std::make_shared<jnivm::String>(std::move(text));
    });
    return vm->GetJavaVM();
}

extern "C" bool dave_jni_load_libraries(const char* directory) {
    auto env = vm->GetJNIEnv();
    auto path = env->NewStringUTF(directory);
    auto type = reinterpret_cast<jclass>(vm->GetEnv()->GetClass("com/unity3d/player/NativeLoader").get());
    using Load = jboolean (*)(JNIEnv*, jclass, jstring);
    const auto result = registeredNative<Load>("com/unity3d/player/NativeLoader", "load", "(Ljava/lang/String;)Z")(env, type, path);
    env->DeleteLocalRef(path);
    if (env->ExceptionCheck()) { env->ExceptionDescribe(); _exit(91); }
    return result == JNI_TRUE;
}

extern "C" void dave_jni_init(void *address) {
    if (!address) {
        for (auto& method : vm->GetEnv()->GetClass("com/unity3d/player/UnityPlayer")->methods)
            if (method->name == "initJni" && method->signature == "(Landroid/content/Context;I)V") address = method->native;
    }
    if (!address) _exit(92);
    using Init = void (*)(JNIEnv*, jobject, jobject, jint);
    reinterpret_cast<Init>(address)(vm->GetJNIEnv(), reinterpret_cast<jobject>(player.get()), reinterpret_cast<jobject>(activity.get()), 0);
}

extern "C" void* dave_jni_native_window(void* raw_env, void* raw_surface) {
    auto env = jnivm::ENV::FromJNIEnv(static_cast<JNIEnv*>(raw_env));
    auto object = jnivm::JNITypes<std::shared_ptr<Surface>>::JNICast(env, reinterpret_cast<jobject>(raw_surface));
    if (!object || object->window != dave_graphics_window()) return nullptr;
    reinterpret_cast<void (*)(void*)>(dave_graphics_lookup("ANativeWindow_acquire"))(object->window);
    return object->window;
}

template<class T> static T unityNative(const char* name, const char* signature) {
    return registeredNative<T>("com/unity3d/player/UnityPlayerForActivityOrService", name, signature);
}

struct LocalFrame {
    JNIEnv* env;
    explicit LocalFrame(JNIEnv* env) : env(env) { if (env->PushLocalFrame(128)) _exit(91); }
    ~LocalFrame() { env->PopLocalFrame(nullptr); }
};

extern "C" const char* dave_android_asset_root() { return assets->root.c_str(); }
extern "C" bool dave_android_billing_unavailable() { return billing_unavailable.load(); }
extern "C" void dave_android_prepare_surface() {
    auto target = app_window->game_surface->holder->surface;
    target->window = dave_graphics_window();
    player->jobs.invoke([target] {
        auto env = vm->GetJNIEnv();
        auto object = reinterpret_cast<jobject>(player.get());
        unityNative<void (*)(JNIEnv*, jobject, jint, jobject)>("nativeRecreateGfxState", "(ILandroid/view/Surface;)V")(env, object, 0, reinterpret_cast<jobject>(target.get()));
        unityNative<void (*)(JNIEnv*, jobject)>("nativeSendSurfaceChangedEvent", "()V")(env, object);
        unityNative<void (*)(JNIEnv*, jobject, jboolean)>("nativeFocusChanged", "(Z)V")(env, object, JNI_TRUE);
        unityNative<void (*)(JNIEnv*, jobject)>("nativeResume", "()V")(env, object);
    });
}
using RenderNative = jboolean (*)(JNIEnv*, jobject);
static thread_local RenderNative render_native;

extern "C" bool dave_android_start_renderer() {
    JNIEnv* env = nullptr;
    if (vm->GetJavaVM()->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) return false;
    player->jobs.bind();
    prepareJavaLooper(vm->GetEnv().get());
    render_native = unityNative<RenderNative>("nativeRender", "()Z");
    return true;
}
extern "C" void dave_android_push_frame() {
    if (vm->GetJNIEnv()->PushLocalFrame(128)) _exit(91);
}
extern "C" void dave_android_pop_frame() { vm->GetJNIEnv()->PopLocalFrame(nullptr); }
extern "C" bool dave_android_render_frame() {
    player->jobs.drain();
    drainJavaLooper(thread_looper);
    if (!render_native) _exit(92);
    return render_native(vm->GetJNIEnv(), reinterpret_cast<jobject>(player.get()));
}
extern "C" void dave_android_stop_renderer(void (*release_graphics)()) {
    quitJavaLooper(thread_looper.get());
    thread_looper.reset();
    if (release_graphics) release_graphics();
    render_native = nullptr;
    vm->GetJavaVM()->DetachCurrentThread();
}
extern "C" bool dave_android_poll_ui(bool initialized, void (*after_jobs)()) {
    LocalFrame references(vm->GetJNIEnv());
    ui_jobs.drain();
    drainMainLooper();
    if (after_jobs) after_jobs();
    const bool running = dave_graphics_poll();
    updateDisplayListeners();
    updateInputListeners();
    if (initialized) for (const auto& event : dave_input_events()) {
        auto value = inputEvent(vm->GetEnv().get(), event);
        auto inject = registeredNative<jboolean (*)(JNIEnv*, jobject, jobject)>("com/unity3d/player/UnityPlayer", "nativeInjectEvent", "(Landroid/view/InputEvent;)Z");
        inject(vm->GetJNIEnv(), reinterpret_cast<jobject>(player.get()), reinterpret_cast<jobject>(value.get()));
        if (vm->GetJNIEnv()->ExceptionCheck()) { vm->GetJNIEnv()->ExceptionDescribe(); _exit(91); }
    }
    updateWindowLayout();
    return running;
}
extern "C" void dave_android_stop_workers() { stopHandlerThreads(); stopFmodAudio(); }

extern "C" void dave_android_memory_usage_changed(int level) {
    unityNative<void (*)(JNIEnv*, jobject, jint)>("nativeMemoryUsageChanged", "(I)V")(
        vm->GetJNIEnv(), reinterpret_cast<jobject>(player.get()), level);
}
