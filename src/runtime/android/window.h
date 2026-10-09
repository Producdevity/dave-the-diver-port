#pragma once
#include <array>

class WindowLayout : public jnivm::Object {
public:
    jint flags = 1024;
    jint width = -1, height = -1;
    jint layoutInDisplayCutoutMode = 3;
    jfloat screenBrightness = -1;
};
class PointerIcon;
class View : public jnivm::Object {
public:
    std::mutex mutex;
    jint system_ui = 7;
    std::shared_ptr<SystemUiListener> listener;
    std::vector<std::shared_ptr<LayoutListener>> layout_listeners;
    std::array<jint, 4> bounds{};
    std::shared_ptr<PointerIcon> pointer_icon;
    jint id = -1;
    std::weak_ptr<View> parent;
    std::vector<std::shared_ptr<View>> children;
};
class ViewGroup : public View {};
class FrameLayout : public ViewGroup {};
class SurfaceHolder : public jnivm::Object { public: std::shared_ptr<Surface> surface; };
class SurfaceView : public View { public: std::shared_ptr<SurfaceHolder> holder; };
class Window : public jnivm::Object {
public:
    std::shared_ptr<WindowLayout> attributes;
    std::shared_ptr<View> decor;
    std::shared_ptr<SurfaceView> game_surface;
};
static std::shared_ptr<Window> app_window;
struct WindowBackend {
    void (*size)(int*, int*);
    bool (*fullscreen)();
    void (*keep_awake)(bool);
};
static WindowBackend window_backend{dave_graphics_size, dave_graphics_fullscreen, dave_graphics_keep_awake};

static void layoutChanged(jnivm::ENV* env, LayoutListener* listener, std::shared_ptr<View> view,
                          jint left, jint top, jint right, jint bottom,
                          jint old_left, jint old_top, jint old_right, jint old_bottom) {
    auto args = std::make_shared<jnivm::Array<jnivm::Object>>(9);
    (*args)[0] = view;
    size_t i = 1;
    for (auto coordinate : {left, top, right, bottom, old_left, old_top, old_right, old_bottom}) {
        auto value = std::make_shared<Integer>();
        value->clazz = env->GetClass("java/lang/Integer");
        value->value = coordinate;
        (*args)[i++] = value;
    }
    invokeProxy(env, dynamic_cast<InterfaceProxy*>(listener), "android/view/View$OnLayoutChangeListener", "onLayoutChange", "(Landroid/view/View;IIIIIIII)V", args);
}

static std::shared_ptr<View> findView(const std::shared_ptr<View>& view, jint id) {
    if (id == -1) return nullptr;
    std::vector<std::shared_ptr<View>> children;
    {
        std::lock_guard<std::mutex> lock(view->mutex);
        if (view->id == id) return view;
        children = view->children;
    }
    for (const auto& child : children) if (auto match = findView(child, id)) return match;
    return nullptr;
}

static void layoutView(const std::shared_ptr<View>& view, int width, int height) {
    const std::array<jint, 4> bounds{0, 0, width, height};
    std::array<jint, 4> previous;
    std::vector<std::shared_ptr<LayoutListener>> listeners;
    std::vector<std::shared_ptr<View>> children;
    {
        std::lock_guard<std::mutex> lock(view->mutex);
        if (view->bounds == bounds) return;
        previous = view->bounds;
        view->bounds = bounds;
        listeners = view->layout_listeners;
        children = view->children;
    }
    for (const auto& child : children) layoutView(child, width, height);
    for (const auto& listener : listeners)
        layoutChanged(vm->GetEnv().get(), listener.get(), view, bounds[0], bounds[1], bounds[2], bounds[3], previous[0], previous[1], previous[2], previous[3]);
}

static void updateWindowLayout() {
    int width, height;
    window_backend.size(&width, &height);
    layoutView(app_window->decor, width, height);
}

static void applyWindowFlags(jnivm::ENV* env, jint flags) {
    if ((flags & ~(128 | 1024)) || !(flags & 1024) || !window_backend.fullscreen()) {
        javaError(env, "java/lang/UnsupportedOperationException", "window flags require unsupported window mode"); return;
    }
    app_window->attributes->flags = flags;
    ui_jobs.invoke([flags] { window_backend.keep_awake(flags & 128); });
}

static void systemUiChanged(jnivm::ENV* env, SystemUiListener* self, jint flags) {
    auto value = std::make_shared<Integer>();
    value->clazz = env->GetClass("java/lang/Integer");
    value->value = flags;
    auto args = std::make_shared<jnivm::Array<jnivm::Object>>(1);
    (*args)[0] = value;
    invokeProxy(env, dynamic_cast<InterfaceProxy*>(self), "android/view/View$OnSystemUiVisibilityChangeListener", "onSystemUiVisibilityChange", "(I)V", args);
}

static void registerWindow(jnivm::ENV* env) {
    auto activity_info = env->GetClass("android/content/pm/ActivityInfo");
    const char* orientations[] = {"UNSPECIFIED", "LANDSCAPE", "PORTRAIT", "USER", "BEHIND", "SENSOR", "NOSENSOR", "SENSOR_LANDSCAPE", "SENSOR_PORTRAIT", "REVERSE_LANDSCAPE", "REVERSE_PORTRAIT", "FULL_SENSOR", "USER_LANDSCAPE", "USER_PORTRAIT", "FULL_USER", "LOCKED"};
    for (jint i = 0; i < 16; ++i)
        activity_info->HookGetterFunction(env, "SCREEN_ORIENTATION_" + std::string(orientations[i]), [i]() -> jint { return i - 1; });
    auto activity_class = env->GetClass("android/app/Activity");
    activity_class->HookInstanceFunction(env, "getRequestedOrientation", [](Activity* self) -> jint { return self->requested_orientation.load(); });
    activity_class->HookInstanceFunction(env, "setRequestedOrientation", [](jnivm::ENV* e, Activity* self, jint request) {
        if (request < -1 || request > 14) { javaError(e, "java/lang/IllegalArgumentException", "invalid orientation"); return; }
        const auto info = display_backend();
        const bool landscape = info.current.width >= info.current.height;
        const bool wants_landscape = request == 0 || request == 6 || request == 11;
        const bool wants_portrait = request == 1 || request == 7 || request == 12;
        if (info.id < 0 || request == 8 || request == 9 || (wants_landscape && !landscape) || (wants_portrait && landscape)) {
            javaError(e, "java/lang/UnsupportedOperationException", "requested orientation requires rotating the firmware surface"); return;
        }
        self->requested_orientation = request;
        std::fprintf(stderr, "Activity orientation request=%d firmware surface=%dx%d rotation=0\n", request, info.current.width, info.current.height);
    });
    auto layout = env->GetClass<WindowLayout>("android/view/WindowManager$LayoutParams");
    layout->HookGetterFunction(env, "FLAG_KEEP_SCREEN_ON", []() -> jint { return 128; });
    layout->HookGetterFunction(env, "FLAG_FULLSCREEN", []() -> jint { return 1024; });
    layout->HookGetterFunction(env, "BRIGHTNESS_OVERRIDE_NONE", []() -> jfloat { return -1; });
    layout->HookInstanceProperty(env, "flags", &WindowLayout::flags);
    layout->HookInstanceProperty(env, "screenBrightness", &WindowLayout::screenBrightness);
    layout->HookInstanceProperty(env, "layoutInDisplayCutoutMode", &WindowLayout::layoutInDisplayCutoutMode);
    layout->HookInstanceProperty(env, "width", &WindowLayout::width);
    layout->HookInstanceProperty(env, "height", &WindowLayout::height);
    auto view = env->GetClass<View>("android/view/View");
    env->GetClass<ViewGroup>("android/view/ViewGroup")->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("android/view/View")}; };
    auto frame = env->GetClass<FrameLayout>("android/widget/FrameLayout");
    frame->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("android/view/ViewGroup")}; };
    auto surface = env->GetClass<SurfaceView>("android/view/SurfaceView");
    surface->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("android/view/View")}; };
    auto holder = env->GetClass<SurfaceHolder>("android/view/SurfaceHolder");
    surface->HookInstanceFunction(env, "getHolder", [](SurfaceView* self) { return self->holder; });
    holder->HookInstanceFunction(env, "getSurface", [](SurfaceHolder* self) { return self->surface; });
    view->HookInstanceFunction(env, "getId", [](View* self) { std::lock_guard<std::mutex> lock(self->mutex); return self->id; });
    view->HookInstanceFunction(env, "setId", [](View* self, jint id) { std::lock_guard<std::mutex> lock(self->mutex); self->id = id; });
    view->HookInstanceFunction(env, "findViewById", [](View* self, jint id) { return findView(std::static_pointer_cast<View>(self->shared_from_this()), id); });
    view->HookInstanceFunction(env, "getRootView", [](View* self) {
        auto root = std::static_pointer_cast<View>(self->shared_from_this());
        while (auto parent = root->parent.lock()) root = parent;
        return root;
    });
    view->HookInstanceFunction(env, "getResources", [] { return app_resources; });
    view->HookInstanceFunction(env, "getDisplay", [](jnivm::ENV* e, View* self) -> std::shared_ptr<Display> {
        auto root = std::static_pointer_cast<View>(self->shared_from_this());
        while (auto parent = root->parent.lock()) root = parent;
        return root == app_window->decor ? windowDisplay(e) : nullptr;
    });
    env->GetClass<LayoutListener>("android/view/View$OnLayoutChangeListener")->HookInstanceFunction(env, "onLayoutChange", &layoutChanged);
    view->HookInstanceFunction(env, "addOnLayoutChangeListener", [](View* self, std::shared_ptr<LayoutListener> listener) {
        if (!listener) return;
        std::lock_guard<std::mutex> lock(self->mutex);
        if (std::find(self->layout_listeners.begin(), self->layout_listeners.end(), listener) == self->layout_listeners.end()) self->layout_listeners.push_back(std::move(listener));
    });
    view->HookInstanceFunction(env, "removeOnLayoutChangeListener", [](View* self, std::shared_ptr<LayoutListener> listener) {
        std::lock_guard<std::mutex> lock(self->mutex);
        auto& items = self->layout_listeners;
        items.erase(std::remove(items.begin(), items.end(), listener), items.end());
    });
    view->HookGetterFunction(env, "SYSTEM_UI_FLAG_VISIBLE", []() -> jint { return 0; });
    view->HookGetterFunction(env, "SYSTEM_UI_FLAG_LOW_PROFILE", []() -> jint { return 1; });
    view->HookGetterFunction(env, "SYSTEM_UI_FLAG_HIDE_NAVIGATION", []() -> jint { return 2; });
    view->HookGetterFunction(env, "SYSTEM_UI_FLAG_FULLSCREEN", []() -> jint { return 4; });
    view->HookGetterFunction(env, "SYSTEM_UI_FLAG_LAYOUT_STABLE", []() -> jint { return 0x100; });
    view->HookGetterFunction(env, "SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION", []() -> jint { return 0x200; });
    view->HookGetterFunction(env, "SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN", []() -> jint { return 0x400; });
    view->HookGetterFunction(env, "SYSTEM_UI_FLAG_IMMERSIVE", []() -> jint { return 0x800; });
    view->HookGetterFunction(env, "SYSTEM_UI_FLAG_IMMERSIVE_STICKY", []() -> jint { return 0x1000; });
    auto listener = env->GetClass<SystemUiListener>("android/view/View$OnSystemUiVisibilityChangeListener");
    listener->HookInstanceFunction(env, "onSystemUiVisibilityChange", &systemUiChanged);
    auto window = env->GetClass<Window>("android/view/Window");
    app_window = std::make_shared<Window>();
    app_window->clazz = window;
    app_window->attributes = std::make_shared<WindowLayout>();
    app_window->attributes->clazz = layout;
    app_window->decor = std::make_shared<View>();
    app_window->decor->clazz = view;
    auto content = std::make_shared<FrameLayout>();
    content->clazz = frame;
    content->parent = app_window->decor;
    app_window->decor->children.push_back(content);
    app_window->game_surface = std::make_shared<SurfaceView>();
    app_window->game_surface->clazz = surface;
    app_window->game_surface->id = resourceIdentifier(app_resources.get(), "unitySurfaceView", "id", "com.mintrocket.drmobile");
    if (!app_window->game_surface->id) { std::fprintf(stderr, "Original APK has no Unity surface resource\n"); _exit(91); }
    app_window->game_surface->parent = content;
    content->children.push_back(app_window->game_surface);
    app_window->game_surface->holder = std::make_shared<SurfaceHolder>();
    app_window->game_surface->holder->clazz = holder;
    app_window->game_surface->holder->surface = std::make_shared<Surface>();
    app_window->game_surface->holder->surface->clazz = env->GetClass("android/view/Surface");
    env->GetClass("android/app/Activity")->HookInstanceFunction(env, "getWindow", [] { return app_window; });
    env->GetClass("android/app/Activity")->HookInstanceFunction(env, "findViewById", [](jint id) { return findView(app_window->decor, id); });
    window->HookInstanceFunction(env, "getAttributes", [](Window* self) { return self->attributes; });
    window->HookInstanceFunction(env, "getDecorView", [](Window* self) { return self->decor; });
    window->HookInstanceFunction(env, "addFlags", [](jnivm::ENV* e, Window* self, jint flags) { applyWindowFlags(e, self->attributes->flags | flags); });
    window->HookInstanceFunction(env, "clearFlags", [](jnivm::ENV* e, Window* self, jint flags) { applyWindowFlags(e, self->attributes->flags & ~flags); });
    window->HookInstanceFunction(env, "setFlags", [](jnivm::ENV* e, Window* self, jint flags, jint mask) { applyWindowFlags(e, (self->attributes->flags & ~mask) | (flags & mask)); });
    window->HookInstanceFunction(env, "setAttributes", [](jnivm::ENV* e, Window* self, std::shared_ptr<WindowLayout> attributes) {
        if (!attributes) { javaError(e, "java/lang/NullPointerException", "null window attributes"); return; }
        if (attributes->screenBrightness != -1 || attributes->width != -1 || attributes->height != -1 || attributes->layoutInDisplayCutoutMode < 0 || attributes->layoutInDisplayCutoutMode > 3) {
            javaError(e, "java/lang/UnsupportedOperationException", "unsupported window attributes"); return;
        }
        applyWindowFlags(e, attributes->flags);
        if (!e->GetJNIEnv()->ExceptionCheck()) self->attributes = attributes;
    });
    view->HookInstanceFunction(env, "getWidth", []() -> jint { int width, height; window_backend.size(&width, &height); return width; });
    view->HookInstanceFunction(env, "getHeight", []() -> jint { int width, height; window_backend.size(&width, &height); return height; });
    const char* edges[] = {"getLeft", "getTop", "getRight", "getBottom"};
    for (unsigned i = 0; i < 4; ++i)
        view->HookInstanceFunction(env, edges[i], [i](View* self) -> jint {
            std::lock_guard<std::mutex> lock(self->mutex);
            return self->bounds[i];
        });
    view->HookInstanceFunction(env, "getSystemUiVisibility", [](View* self) -> jint { std::lock_guard<std::mutex> lock(self->mutex); return self->system_ui; });
    view->HookInstanceFunction(env, "setOnSystemUiVisibilityChangeListener", [](View* self, std::shared_ptr<SystemUiListener> callback) { std::lock_guard<std::mutex> lock(self->mutex); self->listener = callback; });
    view->HookInstanceFunction(env, "setSystemUiVisibility", [](jnivm::ENV* e, View* self, jint flags) {
        if (flags & ~0x1f07) { javaError(e, "java/lang/IllegalArgumentException", "unsupported system UI flags"); return; }
        auto owner = std::static_pointer_cast<View>(self->shared_from_this());
        ui_jobs.invoke([owner, flags] {
            auto env = vm->GetEnv();
            if (!window_backend.fullscreen()) { javaError(env.get(), "java/lang/UnsupportedOperationException", "fullscreen SDL window unavailable"); return; }
            std::shared_ptr<SystemUiListener> listener;
            {
                std::lock_guard<std::mutex> lock(owner->mutex);
                if ((owner->system_ui ^ flags) & 7) listener = owner->listener;
                owner->system_ui = flags;
            }
            std::fprintf(stderr, "View system UI request=0x%x fullscreen=1 (no Android system bars)\n", flags);
            if (listener) systemUiChanged(env.get(), listener.get(), flags & 7);
        });
    });
}
