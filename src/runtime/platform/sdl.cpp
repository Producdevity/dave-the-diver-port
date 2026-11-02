#include "../android/graphics.h"
#include <SDL.h>
#include <SDL_egl.h>
#include <dlfcn.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <atomic>
#include <algorithm>
#include <time.h>
#include <vector>
#include <string>
#include <mutex>
#include <unistd.h>
#include <sys/syscall.h>
#include "surface_lease.h"

#define SDL_FUNCTIONS(X) \
 X(SDL_Init) X(SDL_Quit) X(SDL_GetError) X(SDL_ClearError) X(SDL_GetVersion) X(SDL_GetCurrentVideoDriver) \
 X(SDL_GL_SetAttribute) X(SDL_CreateWindow) X(SDL_DestroyWindow) X(SDL_GL_CreateContext) \
 X(SDL_GL_DeleteContext) X(SDL_GL_MakeCurrent) X(SDL_GL_GetCurrentContext) X(SDL_GL_GetCurrentWindow) \
 X(SDL_GL_GetDrawableSize) X(SDL_GL_SwapWindow) X(SDL_GL_SetSwapInterval) X(SDL_GL_GetSwapInterval) X(SDL_GL_GetProcAddress) X(SDL_PollEvent) \
 X(SDL_GetWindowFlags) X(SDL_DisableScreenSaver) X(SDL_EnableScreenSaver) X(SDL_IsScreenSaverEnabled) \
 X(SDL_GetWindowDisplayIndex) X(SDL_GetNumVideoDisplays) X(SDL_GetCurrentDisplayMode) X(SDL_GetNumDisplayModes) X(SDL_GetDisplayMode)
#define DECLARE(name) static decltype(&name) host_##name;
SDL_FUNCTIONS(DECLARE)
#undef DECLARE
static void* sdl;
static void* egl;
static SDL_Window* window;
static SDL_Cursor* active_cursor;
static SDL_GLContext bootstrap_context;
static EGLDisplay display;
static EGLSurface surface;
static EGLConfig config;
static EGLint config_id;
static EGLint framebuffer_encoding;
static int direct_interval = -999;
static size_t direct_frames;
static std::atomic<int> window_refs{1};
static thread_local EGLint error = EGL_SUCCESS;
static std::mutex display_mutex;
static DaveDisplayInfo display_info;
static std::vector<DaveLocale> preferred_locales;
static SurfaceLease window_surface_lease;
static std::mutex surface_mutex;
static thread_local bool window_surface_bound = false;
static EGLSurface guest_window_surface = EGL_NO_SURFACE;
static unsigned char direct_surface_token;
static EGLSurface directSurfaceToken() { return reinterpret_cast<EGLSurface>(&direct_surface_token); }
static EGLSurface nativeSurface(EGLSurface target) {
    return target == directSurfaceToken() ? surface : target;
}
extern "C" void dave_frame_presented();
extern "C" void dave_frame_swap_begin(int interval);
static int guest_width = 0, guest_height = 0, guest_interval = 1;
static EGLint guest_colorspace = EGL_GL_COLORSPACE_LINEAR_KHR;

template<class T> static T function(void* library, const char* name) {
    auto result = reinterpret_cast<T>(dlsym(library, name));
    if (!result) { std::fprintf(stderr, "Missing firmware function %s: %s\n", name, dlerror()); _exit(90); }
    return result;
}
template<class T> static T native(const char* name) { return function<T>(egl, name); }
extern "C" bool dave_graphics_texture_swizzle_supported() {
    if (!egl || display == EGL_NO_DISPLAY)
        return false;
    const auto context = native<decltype(&eglGetCurrentContext)>("eglGetCurrentContext")();
    if (context == EGL_NO_CONTEXT)
        return false;
    EGLint version = 0;
    return native<decltype(&eglQueryContext)>("eglQueryContext")(
               display, context, EGL_CONTEXT_CLIENT_VERSION, &version) && version >= 3;
}
[[noreturn]] static void fail(const char* operation) {
    std::fprintf(stderr, "Graphics failure: %s: %s\n", operation, host_SDL_GetError());
    _exit(90);
}
#include "input.h"
#include "presentation.h"
static void updateLocales() {
    std::vector<DaveLocale> current;
    auto query = reinterpret_cast<decltype(&SDL_GetPreferredLocales)>(dlsym(sdl, "SDL_GetPreferredLocales"));
    if (query) {
        if (auto values = query()) {
            for (auto item = values; item->language; ++item) {
                current.push_back({item->language, item->country ? item->country : ""});
                std::fprintf(stderr, "Firmware preferred locale=%s_%s\n", item->language, item->country ? item->country : "");
            }
            function<decltype(&SDL_free)>(sdl, "SDL_free")(values);
        }
    }
    if (current.empty()) std::fprintf(stderr, "Firmware locale unavailable; Java root locale used\n");
    std::lock_guard<std::mutex> lock(display_mutex);
    preferred_locales = std::move(current);
}

std::vector<DaveLocale> dave_preferred_locales() {
    std::lock_guard<std::mutex> lock(display_mutex);
    return preferred_locales;
}

static void updateDisplay() {
    DaveDisplayInfo next;
    next.connected_displays = host_SDL_GetNumVideoDisplays();
    if (next.connected_displays < 1) fail("SDL_GetNumVideoDisplays");
    next.id = host_SDL_GetWindowDisplayIndex(window);
    if (next.id < 0) fail("SDL_GetWindowDisplayIndex");
    SDL_DisplayMode current{};
    if (host_SDL_GetCurrentDisplayMode(next.id, &current)) fail("SDL_GetCurrentDisplayMode");
    const auto count = host_SDL_GetNumDisplayModes(next.id);
    if (count < 0) fail("SDL_GetNumDisplayModes");
    auto add = [&next](SDL_DisplayMode source) {
        for (const auto& mode : next.modes)
            if (mode.width == source.w && mode.height == source.h && mode.refresh_rate == source.refresh_rate) return mode;
        DaveDisplayMode mode{static_cast<int>(next.modes.size()) + 1, source.w, source.h, static_cast<float>(source.refresh_rate)};
        next.modes.push_back(mode);
        return mode;
    };
    for (int i = 0; i < count; ++i) {
        SDL_DisplayMode mode{};
        if (host_SDL_GetDisplayMode(next.id, i, &mode)) fail("SDL_GetDisplayMode");
        add(mode);
    }
    next.current = add(current);
    std::lock_guard<std::mutex> lock(display_mutex);
    if (display_info.id != next.id || display_info.current.id != next.current.id || display_info.current.refresh_rate != next.current.refresh_rate)
        std::fprintf(stderr, "Firmware display=%d mode=%d %dx%d refresh=%.3fHz modes=%zu\n", next.id, next.current.id, next.current.width, next.current.height, next.current.refresh_rate, next.modes.size());
    display_info = std::move(next);
}

DaveDisplayInfo dave_graphics_display() {
    std::lock_guard<std::mutex> lock(display_mutex);
    return display_info;
}

extern "C" void dave_graphics_init() {
    sdl = dlopen("libSDL2-2.0.so.0", RTLD_NOW | RTLD_LOCAL);
    egl = dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!sdl || !egl) { std::fprintf(stderr, "Firmware SDL/EGL load failed: %s\n", dlerror()); _exit(90); }
#define LOAD(name) host_##name = function<decltype(&name)>(sdl, #name);
    SDL_FUNCTIONS(LOAD)
#undef LOAD
    if (host_SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMECONTROLLER | SDL_INIT_SENSOR) != 0) fail("SDL_Init");
    initializeInput();
    updateLocales();
    for (auto item : {std::make_pair(SDL_GL_CONTEXT_PROFILE_MASK, static_cast<int>(SDL_GL_CONTEXT_PROFILE_ES)),
                     std::make_pair(SDL_GL_CONTEXT_MAJOR_VERSION, 3), std::make_pair(SDL_GL_CONTEXT_MINOR_VERSION, 0),
                     std::make_pair(SDL_GL_RED_SIZE, 8), std::make_pair(SDL_GL_GREEN_SIZE, 8),
                     std::make_pair(SDL_GL_BLUE_SIZE, 8), std::make_pair(SDL_GL_ALPHA_SIZE, 8),
                     std::make_pair(SDL_GL_DEPTH_SIZE, 24), std::make_pair(SDL_GL_STENCIL_SIZE, 8),
                     std::make_pair(SDL_GL_DOUBLEBUFFER, 1)}) {
        if (host_SDL_GL_SetAttribute(item.first, item.second)) fail("SDL_GL_SetAttribute");
    }
    for (int srgb : {1, 0}) {
        if (host_SDL_GL_SetAttribute(SDL_GL_FRAMEBUFFER_SRGB_CAPABLE, srgb)) continue;
        window = host_SDL_CreateWindow("DAVE THE DIVER", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                                      640, 480, SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN_DESKTOP);
        if (!window) continue;
        bootstrap_context = host_SDL_GL_CreateContext(window);
        if (bootstrap_context) break;
        host_SDL_DestroyWindow(window);
        window = nullptr;
    }
    if (!bootstrap_context) fail("SDL_GL_CreateContext");
    updateDisplay();
    display = native<decltype(&eglGetCurrentDisplay)>("eglGetCurrentDisplay")();
    surface = native<decltype(&eglGetCurrentSurface)>("eglGetCurrentSurface")(EGL_DRAW);
    auto context = native<decltype(&eglGetCurrentContext)>("eglGetCurrentContext")();
    if (!display || !surface || context != bootstrap_context) fail("SDL/native EGL context identity");
    if (!native<decltype(&eglQueryContext)>("eglQueryContext")(display, context, EGL_CONFIG_ID, &config_id)) fail("eglQueryContext");
    EGLint attributes[] = {EGL_CONFIG_ID, config_id, EGL_NONE};
    EGLint count = 0;
    if (!native<decltype(&eglChooseConfig)>("eglChooseConfig")(display, attributes, &config, 1, &count) || count != 1) fail("SDL EGL config");
    SDL_version version;
    host_SDL_GetVersion(&version);
    int width, height;
    host_SDL_GL_GetDrawableSize(window, &width, &height);
    auto string = reinterpret_cast<const unsigned char* (*)(unsigned)>(host_SDL_GL_GetProcAddress("glGetString"));
    std::fprintf(stderr, "Firmware SDL %u.%u.%u driver=%s drawable=%dx%d EGL config=%d context=%p\nGL version=%s renderer=%s\n",
        version.major, version.minor, version.patch, host_SDL_GetCurrentVideoDriver(), width, height, config_id, context,
        string ? reinterpret_cast<const char*>(string(0x1f02)) : "?", string ? reinterpret_cast<const char*>(string(0x1f01)) : "?");
    const auto gl_extensions = string ? reinterpret_cast<const char*>(string(0x1f03)) : nullptr;
    std::fprintf(stderr, "GL compressed formats ASTC_LDR=%d ASTC_HDR=%d\n",
        gl_extensions && std::strstr(gl_extensions, "GL_KHR_texture_compression_astc_ldr"),
        gl_extensions && std::strstr(gl_extensions, "GL_KHR_texture_compression_astc_hdr"));
    gpu.load();
    int encoding = -1;
    gpu.glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_BACK, GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING, &encoding);
    std::fprintf(stderr, "Firmware default framebuffer encoding=%x error=%x\nEGL extensions=%s\n",
        encoding, gpu.glGetError(),
        native<decltype(&eglQueryString)>("eglQueryString")(display, EGL_EXTENSIONS));
    framebuffer_encoding = encoding;
    if (host_SDL_GL_MakeCurrent(nullptr, nullptr)) fail("release bootstrap context");
}

static EGLDisplay getDisplay(EGLNativeDisplayType requested) {
    if (requested == EGL_DEFAULT_DISPLAY) return display;
    error = EGL_BAD_PARAMETER;
    return EGL_NO_DISPLAY;
}
static const char* queryString(EGLDisplay d, EGLint name) {
    return native<decltype(&eglQueryString)>("eglQueryString")(d, name);
}
static EGLContext createContext(EGLDisplay d, EGLConfig c, EGLContext shared, const EGLint* attributes) {
    const auto result = native<decltype(&eglCreateContext)>("eglCreateContext")(d, c, shared, attributes);
    std::fprintf(stderr, "Guest EGL context=%p shared=%p attributes:", result, shared);
    for (int i = 0; attributes && i < 32 && attributes[i] != EGL_NONE; i += 2)
        std::fprintf(stderr, " %x=%x", attributes[i], attributes[i + 1]);
    std::fprintf(stderr, "\n");
    return result;
}
static EGLBoolean chooseConfig(EGLDisplay d, const EGLint* attributes, EGLConfig* output, EGLint size, EGLint* count) {
    if (d != display) { error = EGL_BAD_DISPLAY; return EGL_FALSE; }
    if (!count || size < 0) { error = EGL_BAD_PARAMETER; return EGL_FALSE; }
    auto choose = native<decltype(&eglChooseConfig)>("eglChooseConfig");
    EGLint total = 0;
    if (!choose(d, attributes, nullptr, 0, &total)) return EGL_FALSE;
    std::vector<EGLConfig> configs(total);
    if (total && !choose(d, attributes, configs.data(), total, &total)) return EGL_FALSE;
    *count = 0;
    for (auto candidate : configs) {
        EGLint id = 0;
        if (native<decltype(&eglGetConfigAttrib)>("eglGetConfigAttrib")(d, candidate, EGL_CONFIG_ID, &id) && id == config_id) {
            if (!output) *count = 1;
            else if (size) { output[0] = candidate; *count = 1; }
            break;
        }
    }
    std::fprintf(stderr, "Unity eglChooseConfig compatible=%d native=%d\n", *count, total);
    return EGL_TRUE;
}
static EGLSurface createWindowSurface(EGLDisplay d, EGLConfig c, EGLNativeWindowType w, const EGLint* attributes) {
    std::lock_guard<std::mutex> lock(surface_mutex);
    if (d != display) { error = EGL_BAD_DISPLAY; return EGL_NO_SURFACE; }
    if (reinterpret_cast<void*>(w) != &window_refs) { error = EGL_BAD_NATIVE_WINDOW; return EGL_NO_SURFACE; }
    EGLint id = 0;
    if (!native<decltype(&eglGetConfigAttrib)>("eglGetConfigAttrib")(d, c, EGL_CONFIG_ID, &id)) return EGL_NO_SURFACE;
    if (id != config_id) { error = EGL_BAD_MATCH; return EGL_NO_SURFACE; }
    if (window_surface_lease.valid()) { error = EGL_BAD_ALLOC; return EGL_NO_SURFACE; }
    int width = 0, height = 0;
    host_SDL_GL_GetDrawableSize(window, &width, &height);
    std::vector<EGLint> translated{EGL_WIDTH, width, EGL_HEIGHT, height};
    EGLint colorspace = EGL_GL_COLORSPACE_LINEAR_KHR;
    bool direct_attributes = true;
    for (const EGLint* item = attributes; item && item[0] != EGL_NONE; item += 2) {
        std::fprintf(stderr, "Unity requests surface attribute %x=%x\n", item[0], item[1]);
        if (item[0] != EGL_RENDER_BUFFER && item[0] != EGL_VG_COLORSPACE && item[0] != EGL_VG_ALPHA_FORMAT && item[0] != EGL_GL_COLORSPACE_KHR) {
            std::fprintf(stderr, "Unsupported window surface attribute %x=%x\n", item[0], item[1]);
            error = EGL_BAD_ATTRIBUTE;
            return EGL_NO_SURFACE;
        }
        if (item[0] == EGL_RENDER_BUFFER) {
            if (item[1] != EGL_BACK_BUFFER) { error = EGL_BAD_MATCH; return EGL_NO_SURFACE; }
            continue;
        }
        if (item[0] == EGL_GL_COLORSPACE_KHR) colorspace = item[1];
        else direct_attributes = false;
        translated.push_back(item[0]);
        translated.push_back(item[1]);
    }
    translated.push_back(EGL_NONE);
    const bool direct = !asyncPresentationEnabled() && direct_attributes &&
        ((colorspace == EGL_GL_COLORSPACE_SRGB_KHR && framebuffer_encoding == GL_SRGB) ||
         (colorspace == EGL_GL_COLORSPACE_LINEAR_KHR && framebuffer_encoding == GL_LINEAR));
    if (direct) {
        while (!presenters.empty()) destroyPresenter(presenters.begin()->first);
        stopAsyncPresentation();
    }
    auto created = direct ? directSurfaceToken() : native<decltype(&eglCreatePbufferSurface)>("eglCreatePbufferSurface")(d, c, translated.data());
    if (!created) return EGL_NO_SURFACE;
    if (!window_surface_lease.acquire()) fail("guest surface acquisition race");
    guest_window_surface = created;
    guest_width = width;
    guest_height = height;
    guest_colorspace = colorspace;
    guest_interval = 1;
    direct_interval = -999;
    std::fprintf(stderr, "Created guest window surface=%p size=%dx%d colorspace=%x mode=%s SDL=%p\n", created, width, height, colorspace, direct ? "direct" : "copy", surface);
    return created;
}
static void surfaceBinding(bool current) {
    if (!window_surface_lease.changeBinding(window_surface_bound, current)) fail("invalid window surface binding transition");
    if (current != window_surface_bound)
        std::fprintf(stderr, "Window surface binding tid=%ld previous=%d current=%d total=%zu\n", syscall(SYS_gettid), window_surface_bound, current, window_surface_lease.bindingCount());
    window_surface_bound = current;
    if (!window_surface_lease.valid()) guest_window_surface = EGL_NO_SURFACE;
}
static EGLBoolean makeCurrent(EGLDisplay d, EGLSurface draw, EGLSurface read, EGLContext context) {
    std::lock_guard<std::mutex> lock(surface_mutex);
    if (d != display) { error = EGL_BAD_DISPLAY; return EGL_FALSE; }
    if ((draw == directSurfaceToken() || read == directSurfaceToken()) &&
        guest_window_surface != directSurfaceToken()) { error = EGL_BAD_SURFACE; return EGL_FALSE; }
    const bool binds_window = guest_window_surface && (draw == guest_window_surface || read == guest_window_surface);
    if (binds_window && !window_surface_lease.canBind()) {
        std::fprintf(stderr, "Denied pending surface bind tid=%ld surface=%p bindings=%zu\n", syscall(SYS_gettid), draw, window_surface_lease.bindingCount());
        error = EGL_BAD_SURFACE; return EGL_FALSE;
    }
    if (host_SDL_GL_GetCurrentContext()) {
        if (host_SDL_GL_MakeCurrent(nullptr, nullptr)) fail("release SDL before offscreen context");
        surfaceBinding(false);
    }
    const auto result = native<decltype(&eglMakeCurrent)>("eglMakeCurrent")(d, nativeSurface(draw), nativeSurface(read), context);
    if (result) surfaceBinding(binds_window);
    else if (draw == directSurfaceToken() || read == directSurfaceToken()) {
        error = native<decltype(&eglGetError)>("eglGetError")();
        std::fprintf(stderr, "Direct makeCurrent failed tid=%ld draw=%p read=%p context=%p guest=%p SDL=%p error=%x lease=%d bindings=%zu\n", syscall(SYS_gettid), draw, read, context, guest_window_surface, surface, error, window_surface_lease.canBind(), window_surface_lease.bindingCount());
        _exit(90);
    }
    return result;
}
static EGLBoolean swapBuffers(EGLDisplay d, EGLSurface s) {
    std::lock_guard<std::mutex> lock(surface_mutex);
    if (d != display) { error = EGL_BAD_DISPLAY; return EGL_FALSE; }
    if (s != guest_window_surface) return native<decltype(&eglSwapBuffers)>("eglSwapBuffers")(d, s);
    if (!window_surface_lease.valid()) { error = EGL_BAD_SURFACE; return EGL_FALSE; }
    if (s == directSurfaceToken()) {
        const auto context = native<decltype(&eglGetCurrentContext)>("eglGetCurrentContext")();
        if (!context || native<decltype(&eglGetCurrentSurface)>("eglGetCurrentSurface")(EGL_DRAW) != surface) {
            error = EGL_BAD_CURRENT_SURFACE; return EGL_FALSE;
        }
        if (host_SDL_GL_GetCurrentContext() != context && host_SDL_GL_MakeCurrent(window, context)) fail("bind direct SDL context");
        if (direct_interval != guest_interval) {
            if (host_SDL_GL_SetSwapInterval(guest_interval)) fail("direct swap interval");
            direct_interval = guest_interval;
        }
        dave_frame_swap_begin(guest_interval);
        auto swap_window = reinterpret_cast<int (*)(SDL_Window*)>(dlsym(sdl, "SDL_GL_SwapWindowWithResult"));
        if (swap_window) {
            if (swap_window(window)) fail("direct SDL swap");
        } else {
            host_SDL_ClearError();
            host_SDL_GL_SwapWindow(window);
            if (*host_SDL_GetError()) fail("direct SDL swap");
        }
        const auto current_surface = native<decltype(&eglGetCurrentSurface)>("eglGetCurrentSurface")(EGL_DRAW);
        if (!current_surface || native<decltype(&eglGetCurrentContext)>("eglGetCurrentContext")() != context) fail("direct swap context changed");
        if (current_surface != surface) {
            std::fprintf(stderr, "SDL replaced display surface old=%p new=%p guest=%p\n", surface, current_surface, s);
            surface = current_surface;
        }
        ++presented_frames;
        dave_frame_presented();
        if (++direct_frames <= 3) std::fprintf(stderr, "Presented direct guest swap=%zu encoding=%x SDL=%p current=%p context=%p\n", direct_frames, framebuffer_encoding, surface, native<decltype(&eglGetCurrentSurface)>("eglGetCurrentSurface")(EGL_DRAW), native<decltype(&eglGetCurrentContext)>("eglGetCurrentContext")());
        return EGL_TRUE;
    }
    if (asyncPresentationEnabled())
        return presentSurfaceAsync(s, guest_width, guest_height, guest_colorspace == EGL_GL_COLORSPACE_SRGB_KHR, guest_interval) ? EGL_TRUE : EGL_FALSE;
    const auto presented = presentSurface(s, guest_width, guest_height, guest_colorspace == EGL_GL_COLORSPACE_SRGB_KHR, guest_interval, true);
    if (presented) dave_frame_presented();
    return presented ? EGL_TRUE : EGL_FALSE;
}
static EGLBoolean swapInterval(EGLDisplay d, EGLint interval) {
    std::lock_guard<std::mutex> lock(surface_mutex);
    if (d != display) { error = EGL_BAD_DISPLAY; return EGL_FALSE; }
    auto result = native<decltype(&eglSwapInterval)>("eglSwapInterval")(d, interval);
    if (result && native<decltype(&eglGetCurrentSurface)>("eglGetCurrentSurface")(EGL_DRAW) == nativeSurface(guest_window_surface)) {
        EGLint minimum = 0, maximum = 0;
        if (!native<decltype(&eglGetConfigAttrib)>("eglGetConfigAttrib")(d, config, EGL_MIN_SWAP_INTERVAL, &minimum) ||
            !native<decltype(&eglGetConfigAttrib)>("eglGetConfigAttrib")(d, config, EGL_MAX_SWAP_INTERVAL, &maximum)) fail("surface swap interval limits");
        guest_interval = std::max(minimum, std::min(interval, maximum));
    }
    return result;
}
static EGLBoolean destroySurface(EGLDisplay d, EGLSurface target) {
    std::lock_guard<std::mutex> lock(surface_mutex);
    if (d != display) { error = EGL_BAD_DISPLAY; return EGL_FALSE; }
    std::fprintf(stderr, "Unity eglDestroySurface target=%p SDL=%p draw=%p read=%p\n", target, surface,
        native<decltype(&eglGetCurrentSurface)>("eglGetCurrentSurface")(EGL_DRAW),
        native<decltype(&eglGetCurrentSurface)>("eglGetCurrentSurface")(EGL_READ));
    if (target == directSurfaceToken()) {
        if (target != guest_window_surface || !window_surface_lease.valid()) { error = EGL_BAD_SURFACE; return EGL_FALSE; }
        if (!window_surface_lease.destroy()) fail("direct surface lease release");
        if (!window_surface_lease.valid()) guest_window_surface = EGL_NO_SURFACE;
        return EGL_TRUE;
    }
    if (target == guest_window_surface && !window_surface_lease.valid()) { error = EGL_BAD_SURFACE; return EGL_FALSE; }
    const auto result = native<decltype(&eglDestroySurface)>("eglDestroySurface")(d, target);
    if (result && target == guest_window_surface && !window_surface_lease.destroy()) fail("guest surface destruction state");
    if (!window_surface_lease.valid()) guest_window_surface = EGL_NO_SURFACE;
    return result;
}
static EGLBoolean querySurface(EGLDisplay d, EGLSurface target, EGLint attribute, EGLint* value) {
    std::lock_guard<std::mutex> lock(surface_mutex);
    if (d != display) { error = EGL_BAD_DISPLAY; return EGL_FALSE; }
    if (target == directSurfaceToken() && target != guest_window_surface) { error = EGL_BAD_SURFACE; return EGL_FALSE; }
    if (target == guest_window_surface) {
        if (!window_surface_lease.valid()) { error = EGL_BAD_SURFACE; return EGL_FALSE; }
        if (attribute == EGL_GL_COLORSPACE_KHR) {
            if (!value) { error = EGL_BAD_PARAMETER; return EGL_FALSE; }
            *value = guest_colorspace;
            return EGL_TRUE;
        }
    }
    return native<decltype(&eglQuerySurface)>("eglQuerySurface")(d, nativeSurface(target), attribute, value);
}
static EGLBoolean surfaceAttrib(EGLDisplay d, EGLSurface target, EGLint attribute, EGLint value) {
    std::lock_guard<std::mutex> lock(surface_mutex);
    if (d != display) { error = EGL_BAD_DISPLAY; return EGL_FALSE; }
    if (target == directSurfaceToken() && target != guest_window_surface) { error = EGL_BAD_SURFACE; return EGL_FALSE; }
    if (target == guest_window_surface && !window_surface_lease.valid()) { error = EGL_BAD_SURFACE; return EGL_FALSE; }
    return native<decltype(&eglSurfaceAttrib)>("eglSurfaceAttrib")(d, nativeSurface(target), attribute, value);
}
static EGLSurface getCurrentSurface(EGLint which) {
    std::lock_guard<std::mutex> lock(surface_mutex);
    const auto current = native<decltype(&eglGetCurrentSurface)>("eglGetCurrentSurface")(which);
    return current && current == surface && guest_window_surface == directSurfaceToken() ? guest_window_surface : current;
}
static EGLBoolean setDamageRegion(EGLDisplay d, EGLSurface target, EGLint* rectangles, EGLint count) {
    std::lock_guard<std::mutex> lock(surface_mutex);
    if (d != display) { error = EGL_BAD_DISPLAY; return EGL_FALSE; }
    if (target == directSurfaceToken() && target != guest_window_surface) { error = EGL_BAD_SURFACE; return EGL_FALSE; }
    auto call = reinterpret_cast<PFNEGLSETDAMAGEREGIONKHRPROC>(native<decltype(&eglGetProcAddress)>("eglGetProcAddress")("eglSetDamageRegionKHR"));
    if (!call) { error = EGL_BAD_ACCESS; return EGL_FALSE; }
    return call(d, nativeSurface(target), rectangles, count);
}
static EGLBoolean destroyContext(EGLDisplay d, EGLContext context) {
    std::lock_guard<std::mutex> lock(surface_mutex);
    if (d != display) { error = EGL_BAD_DISPLAY; return EGL_FALSE; }
    destroyPresenter(context);
    if (async_presentation && async_presentation->guest == context) stopAsyncPresentation();
    const auto result = native<decltype(&eglDestroyContext)>("eglDestroyContext")(d, context);
    std::fprintf(stderr, "Guest EGL destroy context=%p result=%u\n", context, result);
    return result;
}
static EGLBoolean releaseThread() {
    std::lock_guard<std::mutex> lock(surface_mutex);
    if (host_SDL_GL_GetCurrentContext()) {
        if (host_SDL_GL_MakeCurrent(nullptr, nullptr)) fail("SDL context release before eglReleaseThread");
        surfaceBinding(false);
    }
    const auto result = native<decltype(&eglReleaseThread)>("eglReleaseThread")();
    if (result) surfaceBinding(false);
    std::fprintf(stderr, "Unity eglReleaseThread tid=%ld result=%u\n", syscall(SYS_gettid), result);
    return result;
}
static __eglMustCastToProperFunctionPointerType getProcAddress(const char* name) {
    if (!name || !std::strcmp(name, "eglTerminate")) return nullptr;
    if (auto address = dave_graphics_lookup(name)) return reinterpret_cast<__eglMustCastToProperFunctionPointerType>(address);
    return egl ? native<decltype(&eglGetProcAddress)>("eglGetProcAddress")(name) : nullptr;
}
static EGLint getError() { auto result = error; error = EGL_SUCCESS; return result != EGL_SUCCESS ? result : native<decltype(&eglGetError)>("eglGetError")(); }
static void acquire(void* w) { if (w != &window_refs) fail("invalid native window"); ++window_refs; }
static void release(void* w) { if (w != &window_refs || window_refs.fetch_sub(1) <= 1) fail("native window reference underflow"); }
static int width(void* w) { if (w != &window_refs) fail("invalid native window"); int value; host_SDL_GL_GetDrawableSize(window, &value, nullptr); return value; }
static EGLBoolean getConfigAttrib(EGLDisplay d, EGLConfig c, EGLint attribute, EGLint* value) {
    auto result = native<decltype(&eglGetConfigAttrib)>("eglGetConfigAttrib")(d, c, attribute, value);
    if (result && attribute == EGL_NATIVE_VISUAL_ID) {
        std::fprintf(stderr, "Android EGL visual format: native=%x format=1\n", *value);
        *value = 1;
    }
    return result;
}
static int height(void* w) { if (w != &window_refs) fail("invalid native window"); int value; host_SDL_GL_GetDrawableSize(window, nullptr, &value); return value; }
static int format(void* w) { if (w != &window_refs) fail("invalid native window"); return 1; }
static int geometry(void* w, int x, int y, int f) {
    if (w != &window_refs) fail("invalid native window");
    if (((x == 0 && y == 0) || (x == width(w) && y == height(w))) && (f == 0 || f == 1)) return 0;
    std::fprintf(stderr, "Unsupported native window geometry %dx%d format=%d\n", x, y, f); _exit(90);
}
extern "C" void* dave_graphics_window() { return &window_refs; }
extern "C" int dave_sensor_count() {
    const int count = function<decltype(&SDL_NumSensors)>(sdl, "SDL_NumSensors")();
    std::fprintf(stderr, "Firmware SDL sensors=%d\n", count);
    return count;
}
extern "C" void dave_graphics_size(int* width, int* height) {
    if (!window) fail("window size before graphics initialization");
    host_SDL_GL_GetDrawableSize(window, width, height);
}
extern "C" bool dave_graphics_fullscreen() {
    return window && (host_SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
}
extern "C" void dave_graphics_keep_awake(bool keep) {
    if (!window) fail("screen saver control before graphics initialization");
    if (keep) host_SDL_DisableScreenSaver();
    else host_SDL_EnableScreenSaver();
    std::fprintf(stderr, "Firmware SDL screen saver enabled=%d requested_keep_awake=%d\n", host_SDL_IsScreenSaverEnabled(), keep);
}
extern "C" bool dave_graphics_pointer(const uint32_t* pixels, int width, int height, int x, int y) {
    auto set = function<decltype(&SDL_SetCursor)>(sdl, "SDL_SetCursor");
    auto release = function<decltype(&SDL_FreeCursor)>(sdl, "SDL_FreeCursor");
    SDL_Cursor* next = nullptr;
    if (pixels) {
        auto image = function<decltype(&SDL_CreateRGBSurfaceWithFormatFrom)>(sdl, "SDL_CreateRGBSurfaceWithFormatFrom")(
            const_cast<uint32_t*>(pixels), width, height, 32, width * 4, SDL_PIXELFORMAT_ARGB8888);
        if (!image) return false;
        next = function<decltype(&SDL_CreateColorCursor)>(sdl, "SDL_CreateColorCursor")(image, x, y);
        function<decltype(&SDL_FreeSurface)>(sdl, "SDL_FreeSurface")(image);
        if (!next) { std::fprintf(stderr, "SDL_CreateColorCursor: %s\n", host_SDL_GetError()); return false; }
    }
    set(next ? next : function<decltype(&SDL_GetDefaultCursor)>(sdl, "SDL_GetDefaultCursor")());
    if (active_cursor) release(active_cursor);
    active_cursor = next;
    std::fprintf(stderr, "Firmware cursor bitmap=%dx%d hotspot=%d,%d\n", width, height, x, y);
    return true;
}
extern "C" bool dave_graphics_poll() {
    SDL_Event event;
    while (host_SDL_PollEvent(&event)) {
        inputDeviceEvent(event);
        if (event.type == SDL_LOCALECHANGED) updateLocales();
        if (event.type == SDL_QUIT) return false;
        if (event.type == SDL_DISPLAYEVENT || event.type == SDL_WINDOWEVENT) updateDisplay();
    }
    return true;
}
extern "C" void dave_graphics_release_thread() {
    if (!makeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT)) fail("release rendering thread context");
}
extern "C" void dave_graphics_shutdown() {
    if (active_cursor) {
        function<decltype(&SDL_SetCursor)>(sdl, "SDL_SetCursor")(function<decltype(&SDL_GetDefaultCursor)>(sdl, "SDL_GetDefaultCursor")());
        function<decltype(&SDL_FreeCursor)>(sdl, "SDL_FreeCursor")(active_cursor);
        active_cursor = nullptr;
    }
    shutdownInput();
    while (!presenters.empty()) destroyPresenter(presenters.begin()->first);
    stopAsyncPresentation();
    host_SDL_GL_MakeCurrent(nullptr, nullptr);
    host_SDL_GL_DeleteContext(bootstrap_context);
    host_SDL_DestroyWindow(window);
    window = nullptr;
    { std::lock_guard<std::mutex> lock(display_mutex); display_info = {}; preferred_locales.clear(); }
    host_SDL_Quit();
}
extern "C" void* dave_texture_cache_lookup(const char* name, void* real, void* (*resolve)(const char*));
extern "C" void* dave_render_target_lookup(const char* name, void* real, void* (*resolve)(const char*));
extern "C" void* dave_depth_clear_lookup(const char* name, void* real, void* (*resolve)(const char*));
static void* resolveGL(const char* name) { return reinterpret_cast<void*>(host_SDL_GL_GetProcAddress(name)); }
extern "C" void* dave_graphics_lookup(const char* name) {
    if (!name) return nullptr;
#define MAP(symbol, implementation) if (!std::strcmp(name, symbol)) return reinterpret_cast<void*>(&implementation);
    MAP("eglQueryString", queryString) MAP("eglCreateContext", createContext)
    MAP("eglGetDisplay", getDisplay) MAP("eglGetConfigAttrib", getConfigAttrib) MAP("eglChooseConfig", chooseConfig) MAP("eglCreateWindowSurface", createWindowSurface)
    MAP("eglMakeCurrent", makeCurrent) MAP("eglSwapBuffers", swapBuffers) MAP("eglSwapInterval", swapInterval) MAP("eglGetError", getError)
    MAP("eglDestroySurface", destroySurface) MAP("eglDestroyContext", destroyContext)
    MAP("eglGetCurrentSurface", getCurrentSurface) MAP("eglSetDamageRegionKHR", setDamageRegion)
    MAP("eglQuerySurface", querySurface) MAP("eglSurfaceAttrib", surfaceAttrib)
    MAP("eglReleaseThread", releaseThread) MAP("eglGetProcAddress", getProcAddress)
    MAP("ANativeWindow_fromSurface", dave_jni_native_window) MAP("ANativeWindow_acquire", acquire) MAP("ANativeWindow_release", release)
    MAP("ANativeWindow_getWidth", width) MAP("ANativeWindow_getHeight", height) MAP("ANativeWindow_getFormat", format) MAP("ANativeWindow_setBuffersGeometry", geometry)
#undef MAP
    if (!egl) return nullptr;
    if (!std::strncmp(name, "egl", 3) && std::strcmp(name, "eglTerminate") && std::strcmp(name, "eglDestroySurface")) return dlsym(egl, name);
    if (!std::strncmp(name, "gl", 2)) {
        void* address = reinterpret_cast<void*>(host_SDL_GL_GetProcAddress(name));
        if (auto initialized = dave_render_target_lookup(name, address, resolveGL)) address = initialized;
        if (auto cached = dave_texture_cache_lookup(name, address, resolveGL)) address = cached;
        if (auto elided = dave_depth_clear_lookup(name, address, resolveGL)) return elided;
        return address;
    }
    return nullptr;
}
