#pragma once

class DisplayMode : public jnivm::Object { public: DaveDisplayMode mode{}; };
class Display : public jnivm::Object { public: jint id = -1; };
class DisplayManager : public jnivm::Object {};
class WindowManager : public jnivm::Object {};
class DisplayBounds : public jnivm::Object { public: jint width = 0, height = 0; };
class WindowMetrics : public jnivm::Object { public: std::shared_ptr<DisplayBounds> bounds; };
class DisplayMetrics : public jnivm::Object {
public:
    jint widthPixels = 0, heightPixels = 0;
    jint densityDpi = 160;
    jfloat density = 1, scaledDensity = 1;
};
struct DisplaySubscription {
    std::shared_ptr<DisplayListener> listener;
    std::shared_ptr<JavaHandler> handler;
    DaveDisplayInfo previous;
    std::atomic<bool> active{true};
};
static std::vector<std::shared_ptr<DisplaySubscription>> display_subscriptions;
static std::mutex display_subscriptions_mutex;
static DaveDisplayInfo (*display_backend)() = dave_graphics_display;
static std::shared_ptr<Display> app_display;
static std::mutex app_display_mutex;

static std::shared_ptr<Display> windowDisplay(jnivm::ENV* env) {
    auto info = display_backend();
    if (info.id < 0) return nullptr;
    std::lock_guard<std::mutex> lock(app_display_mutex);
    if (!app_display || app_display->id != info.id) {
        app_display = std::make_shared<Display>();
        app_display->clazz = env->GetClass("android/view/Display");
        app_display->id = info.id;
    }
    return app_display;
}

static DaveDisplayInfo displayInfo(jnivm::ENV* env, Display* self) {
    auto info = display_backend();
    if (info.id != self->id) {
        javaError(env, "java/lang/IllegalStateException", "display no longer attached");
        return {};
    }
    return info;
}

static std::shared_ptr<DisplayMode> displayMode(jnivm::ENV* env, const DaveDisplayMode& source) {
    auto mode = std::make_shared<DisplayMode>();
    mode->clazz = env->GetClass("android/view/Display$Mode");
    mode->mode = source;
    return mode;
}

static void displayChanged(jnivm::ENV* env, DisplayListener* self, const char* name, jint id) {
    auto value = std::make_shared<Integer>();
    value->clazz = env->GetClass("java/lang/Integer");
    value->value = id;
    auto args = std::make_shared<jnivm::Array<jnivm::Object>>(1);
    (*args)[0] = value;
    invokeProxy(env, dynamic_cast<InterfaceProxy*>(self), "android/hardware/display/DisplayManager$DisplayListener", name, "(I)V", args);
}

static void updateDisplayListeners() {
    const auto current = display_backend();
    auto env = vm->GetEnv();
    std::lock_guard<std::mutex> lock(display_subscriptions_mutex);
    for (const auto& subscription : display_subscriptions) {
        const auto& previous = subscription->previous;
        auto post = [&](const char* name, jint id) {
            auto callback = std::make_shared<CallbackRunnable>();
            callback->clazz = env->GetClass("com/portmaster/runtime/CallbackRunnable");
            callback->callback = [subscription, name, id] {
                if (subscription->active) displayChanged(vm->GetEnv().get(), subscription->listener.get(), name, id);
            };
            postDelayed(env.get(), subscription->handler.get(), callback, 0);
        };
        if (previous.id != current.id) {
            if (previous.id >= 0) post("onDisplayRemoved", previous.id);
            if (current.id >= 0) post("onDisplayAdded", current.id);
        } else if (current.id >= 0 && (previous.current.id != current.current.id ||
                   previous.current.width != current.current.width || previous.current.height != current.current.height ||
                   previous.current.refresh_rate != current.current.refresh_rate)) post("onDisplayChanged", current.id);
        subscription->previous = current;
    }
}

static void registerDisplay(jnivm::ENV* env) {
    env->GetClass<Display>("android/view/Display");
    auto metrics = env->GetClass<DisplayMetrics>("android/util/DisplayMetrics");
    metrics->Hook(env, "<init>", [](jnivm::ENV* e) {
        auto result = std::make_shared<DisplayMetrics>();
        result->clazz = e->GetClass("android/util/DisplayMetrics");
        return result;
    });
    metrics->HookInstanceProperty(env, "widthPixels", &DisplayMetrics::widthPixels);
    metrics->HookInstanceProperty(env, "heightPixels", &DisplayMetrics::heightPixels);
    metrics->HookInstanceProperty(env, "densityDpi", &DisplayMetrics::densityDpi);
    metrics->HookInstanceProperty(env, "density", &DisplayMetrics::density);
    metrics->HookInstanceProperty(env, "scaledDensity", &DisplayMetrics::scaledDensity);
    auto listener = env->GetClass<DisplayListener>("android/hardware/display/DisplayManager$DisplayListener");
    for (const char* name : {"onDisplayAdded", "onDisplayChanged", "onDisplayRemoved"})
        listener->HookInstanceFunction(env, name, [name](jnivm::ENV* e, DisplayListener* self, jint id) { displayChanged(e, self, name, id); });
    auto manager_class = env->GetClass<DisplayManager>("android/hardware/display/DisplayManager");
    auto manager = std::make_shared<DisplayManager>();
    manager->clazz = manager_class;
    auto context = env->GetClass("android/content/Context");
    context->HookGetterFunction(env, "DISPLAY_SERVICE", [] { return std::make_shared<jnivm::String>("display"); });
    system_services["display"] = manager;
    auto window_manager_class = env->GetClass<WindowManager>("android/view/WindowManager");
    auto window_manager = std::make_shared<WindowManager>();
    window_manager->clazz = window_manager_class;
    context->HookGetterFunction(env, "WINDOW_SERVICE", [] { return std::make_shared<jnivm::String>("window"); });
    system_services["window"] = window_manager;
    window_manager_class->HookInstanceFunction(env, "getDefaultDisplay", [](jnivm::ENV* e) { return windowDisplay(e); });
    auto bounds = env->GetClass<DisplayBounds>("android/graphics/Rect");
    env->GetClass<WindowMetrics>("android/view/WindowMetrics")->HookInstanceFunction(env, "getBounds", [](WindowMetrics* self) { return self->bounds; });
    bounds->HookInstanceFunction(env, "width", [](DisplayBounds* self) { return self->width; });
    bounds->HookInstanceFunction(env, "height", [](DisplayBounds* self) { return self->height; });
    window_manager_class->HookInstanceFunction(env, "getMaximumWindowMetrics", [](jnivm::ENV* e) -> std::shared_ptr<WindowMetrics> {
        const auto info = display_backend();
        if (info.id < 0) { javaError(e, "java/lang/IllegalStateException", "display no longer attached"); return nullptr; }
        auto result = std::make_shared<WindowMetrics>();
        result->clazz = e->GetClass("android/view/WindowMetrics");
        result->bounds = std::make_shared<DisplayBounds>();
        result->bounds->clazz = e->GetClass("android/graphics/Rect");
        result->bounds->width = info.current.width;
        result->bounds->height = info.current.height;
        return result;
    });
    manager_class->HookInstanceFunction(env, "getDisplay", [](jnivm::ENV* e, jint id) -> std::shared_ptr<Display> {
        auto display = windowDisplay(e);
        return display && display->id == id ? display : nullptr;
    });
    manager_class->HookInstanceFunction(env, "registerDisplayListener", [](jnivm::ENV* e, std::shared_ptr<DisplayListener> listener, std::shared_ptr<JavaHandler> handler) {
        if (!listener) { javaError(e, "java/lang/IllegalArgumentException", "null display listener"); return; }
        std::lock_guard<std::mutex> lock(display_subscriptions_mutex);
        for (const auto& item : display_subscriptions) if (item->listener == listener) return;
        if (!handler) handler = newHandler(e, thread_looper);
        if (!handler) return;
        auto subscription = std::make_shared<DisplaySubscription>();
        subscription->listener = std::move(listener);
        subscription->handler = std::move(handler);
        subscription->previous = display_backend();
        display_subscriptions.push_back(std::move(subscription));
    });
    manager_class->HookInstanceFunction(env, "unregisterDisplayListener", [](jnivm::ENV* e, std::shared_ptr<DisplayListener> listener) {
        if (!listener) { javaError(e, "java/lang/IllegalArgumentException", "null display listener"); return; }
        std::lock_guard<std::mutex> lock(display_subscriptions_mutex);
        for (auto it = display_subscriptions.begin(); it != display_subscriptions.end();) {
            if ((*it)->listener == listener) { (*it)->active = false; it = display_subscriptions.erase(it); }
            else ++it;
        }
    });
    auto mode = env->GetClass<DisplayMode>("android/view/Display$Mode");
    mode->HookInstanceFunction(env, "getModeId", [](DisplayMode* self) -> jint { return self->mode.id; });
    mode->HookInstanceFunction(env, "getPhysicalWidth", [](DisplayMode* self) -> jint { return self->mode.width; });
    mode->HookInstanceFunction(env, "getPhysicalHeight", [](DisplayMode* self) -> jint { return self->mode.height; });
    mode->HookInstanceFunction(env, "getRefreshRate", [](DisplayMode* self) -> jfloat { return self->mode.refresh_rate; });
    auto display = env->GetClass<Display>("android/view/Display");
    display->HookInstanceFunction(env, "getDisplayId", [](Display* self) -> jint { return self->id; });
    // The firmware presentation path exposes an 8-bit sRGB surface without HDR metadata.
    display->HookInstanceFunction(env, "isWideColorGamut", []() -> jboolean { return JNI_FALSE; });
    display->HookInstanceFunction(env, "isHdr", []() -> jboolean { return JNI_FALSE; });
    // SDL presents an already-oriented pixel surface; the runtime applies no additional rotation or dp scaling.
    display->HookInstanceFunction(env, "getRotation", []() -> jint { return 0; });
    display->HookInstanceFunction(env, "getWidth", [](jnivm::ENV* e, Display* self) -> jint { return displayInfo(e, self).current.width; });
    display->HookInstanceFunction(env, "getHeight", [](jnivm::ENV* e, Display* self) -> jint { return displayInfo(e, self).current.height; });
    display->HookInstanceFunction(env, "getRealMetrics", [](jnivm::ENV* e, Display* self, std::shared_ptr<DisplayMetrics> metrics) {
        if (!metrics) { javaError(e, "java/lang/NullPointerException", "null display metrics"); return; }
        const auto info = displayInfo(e, self);
        if (info.id < 0) return;
        metrics->widthPixels = info.current.width;
        metrics->heightPixels = info.current.height;
        metrics->densityDpi = 160;
        metrics->density = metrics->scaledDensity = 1;
    });
    for (const char* name : {"getAppVsyncOffsetNanos", "getPresentationDeadlineNanos"})
        display->HookInstanceFunction(env, name, [name](jnivm::ENV* e) -> jlong {
            javaError(e, "java/lang/UnsupportedOperationException", std::string(name) + ": firmware SDL does not expose Android compositor timing");
            return 0;
        });
    display->HookInstanceFunction(env, "isValid", [](Display* self) -> jboolean { return display_backend().id == self->id; });
    display->HookInstanceFunction(env, "getRefreshRate", [](jnivm::ENV* e, Display* self) -> jfloat { return displayInfo(e, self).current.refresh_rate; });
    display->HookInstanceFunction(env, "getMode", [](jnivm::ENV* e, Display* self) -> std::shared_ptr<DisplayMode> {
        auto info = displayInfo(e, self);
        return info.id < 0 ? nullptr : displayMode(e, info.current);
    });
    display->HookInstanceFunction(env, "getSupportedModes", [](jnivm::ENV* e, Display* self) {
        const auto info = displayInfo(e, self);
        auto result = std::make_shared<jnivm::Array<DisplayMode>>(info.modes.size());
        for (size_t i = 0; i < info.modes.size(); ++i) (*result)[i] = displayMode(e, info.modes[i]);
        return result;
    });
}
