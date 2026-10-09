#pragma once

class EssentialFeature : public virtual jnivm::Object {};
class AppShortcuts : public EssentialFeature {
public:
    std::shared_ptr<Activity> context;
};
static std::mutex app_shortcuts_mutex;
static std::shared_ptr<AppShortcutClickListener> shortcut_listener;
static std::shared_ptr<jnivm::String> launched_shortcut;

static void notifyShortcut(jnivm::ENV* env, const std::shared_ptr<AppShortcutClickListener>& listener,
                           const std::shared_ptr<jnivm::String>& identifier) {
    if (!listener) { javaError(env, "java/lang/NullPointerException", "null shortcut listener"); return; }
    auto jni = env->GetJNIEnv();
    if (jni->PushLocalFrame(4)) return;
    auto type = jni->FindClass("com/voxelbusters/essentialkit/appshortcuts/IAppShortcutClickListener");
    auto argument = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::ToJNIType(env, identifier);
    jni->CallVoidMethod(reinterpret_cast<jobject>(static_cast<jnivm::Object*>(listener.get())),
        jni->GetMethodID(type, "onClick", "(Ljava/lang/String;)V"), argument);
    jni->PopLocalFrame(nullptr);
}

static void registerAppShortcuts(jnivm::ENV* env) {
    auto listener = env->GetClass<AppShortcutClickListener>("com/voxelbusters/essentialkit/appshortcuts/IAppShortcutClickListener");
    listener->HookInstanceFunction(env, "onClick", [](jnivm::ENV* e, AppShortcutClickListener* self, std::shared_ptr<jnivm::String> identifier) {
        auto arguments = std::make_shared<jnivm::Array<jnivm::Object>>(1);
        (*arguments)[0] = identifier;
        invokeProxy(e, dynamic_cast<InterfaceProxy*>(self), "com/voxelbusters/essentialkit/appshortcuts/IAppShortcutClickListener", "onClick", "(Ljava/lang/String;)V", arguments);
    });
    env->GetClass<AppShortcutClickProxy>("com/portmaster/runtime/AppShortcutClickProxy")->baseclasses = [](jnivm::ENV* e) {
        return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/reflect/Proxy"), e->GetClass("com/voxelbusters/essentialkit/appshortcuts/IAppShortcutClickListener")};
    };
    env->GetClass<EssentialFeature>("com/voxelbusters/essentialkit/utilities/common/interfaces/IFeature");
    auto type = env->GetClass<AppShortcuts>("com/voxelbusters/essentialkit/appshortcuts/AppShortcuts");
    type->baseclasses = [](jnivm::ENV* e) {
        return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object"), e->GetClass("com/voxelbusters/essentialkit/utilities/common/interfaces/IFeature")};
    };
    type->Hook(env, "<init>", [](jnivm::ENV* e, std::shared_ptr<Activity> activity) {
        auto result = std::make_shared<AppShortcuts>();
        result->clazz = e->GetClass("com/voxelbusters/essentialkit/appshortcuts/AppShortcuts");
        result->context = std::move(activity);
        return result;
    });
    type->HookGetterFunction(env, "IDENTIFIER_KEY", [] { return std::make_shared<jnivm::String>("identifier"); });
    type->HookGetterFunction(env, "clickListener", [] {
        std::lock_guard<std::mutex> lock(app_shortcuts_mutex);
        return shortcut_listener;
    });
    type->HookSetterFunction(env, "clickListener", [](std::shared_ptr<AppShortcutClickListener> value) {
        std::lock_guard<std::mutex> lock(app_shortcuts_mutex);
        shortcut_listener = std::move(value);
    });
    type->HookInstanceFunction(env, "getFeatureName", [] { return std::make_shared<jnivm::String>("App Shortcuts"); });
    type->Hook(env, "setLaunchedShortcut", [](jnivm::ENV* e, std::shared_ptr<jnivm::String> identifier) {
        std::shared_ptr<AppShortcutClickListener> listener;
        {
            std::lock_guard<std::mutex> lock(app_shortcuts_mutex);
            launched_shortcut = identifier;
            listener = shortcut_listener;
        }
        if (listener) notifyShortcut(e, listener, identifier);
    });
    type->HookInstanceFunction(env, "Initialize", [](jnivm::ENV* e, std::shared_ptr<AppShortcutClickListener> listener) {
        bool pending;
        {
            std::lock_guard<std::mutex> lock(app_shortcuts_mutex);
            shortcut_listener = std::move(listener);
            pending = launched_shortcut != nullptr;
        }
        std::fprintf(stderr, "AppShortcuts.Initialize: pending shortcut=%d\n", pending);
        if (!pending) return;
        auto callback = std::make_shared<CallbackRunnable>();
        callback->clazz = e->GetClass("com/portmaster/runtime/CallbackRunnable");
        callback->callback = [] {
            std::shared_ptr<AppShortcutClickListener> listener;
            std::shared_ptr<jnivm::String> identifier;
            {
                std::lock_guard<std::mutex> lock(app_shortcuts_mutex);
                listener = shortcut_listener;
                identifier = launched_shortcut;
            }
            notifyShortcut(vm->GetEnv().get(), listener, identifier);
        };
        auto handler = newHandler(e, main_looper);
        if (handler) postDelayed(e, handler.get(), callback, 100);
    });
}
