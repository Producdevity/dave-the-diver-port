#pragma once
#include <GLES3/gl3.h>
#include <array>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <thread>
#include <unordered_map>

#define PRESENTATION_GL(X) \
 X(glGetIntegerv) X(glGetError) X(glIsEnabled) X(glGetFramebufferAttachmentParameteriv) \
 X(glCreateShader) X(glShaderSource) X(glCompileShader) X(glGetShaderiv) X(glGetShaderInfoLog) X(glDeleteShader) \
 X(glCreateProgram) X(glAttachShader) X(glLinkProgram) X(glGetProgramiv) X(glGetProgramInfoLog) X(glDeleteProgram) X(glUseProgram) \
 X(glGetUniformLocation) X(glUniform1i) X(glGenVertexArrays) X(glBindVertexArray) X(glDeleteVertexArrays) \
 X(glGenTextures) X(glBindTexture) X(glTexStorage2D) X(glTexParameteri) X(glDeleteTextures) X(glActiveTexture) \
 X(glBindFramebuffer) X(glReadBuffer) X(glCopyTexSubImage2D) X(glViewport) X(glDrawArrays) \
 X(glFenceSync) X(glWaitSync) X(glDeleteSync) X(glFlush) X(glFinish) X(glReadPixels) \
 X(glBindBuffer) X(glPixelStorei) \
 X(glClearColor) X(glClear) X(glEnable) X(glDisable) X(glScissor) X(glGenFramebuffers) X(glDeleteFramebuffers)
struct PresentationGl {
#define DECLARE(name) decltype(&::name) name;
    PRESENTATION_GL(DECLARE)
#undef DECLARE
    void load() {
#define LOAD(name) name = reinterpret_cast<decltype(name)>(host_SDL_GL_GetProcAddress(#name)); if (!name) fail(#name);
        PRESENTATION_GL(LOAD)
#undef LOAD
    }
} gpu;

struct GraphicsBinding {
    EGLContext context = native<decltype(&eglGetCurrentContext)>("eglGetCurrentContext")();
    EGLSurface draw = native<decltype(&eglGetCurrentSurface)>("eglGetCurrentSurface")(EGL_DRAW);
    EGLSurface read = native<decltype(&eglGetCurrentSurface)>("eglGetCurrentSurface")(EGL_READ);
    SDL_GLContext sdl_context = host_SDL_GL_GetCurrentContext();
    SDL_Window* sdl_window = host_SDL_GL_GetCurrentWindow();
    void restore() const {
        if (host_SDL_GL_GetCurrentContext() && host_SDL_GL_MakeCurrent(nullptr, nullptr)) fail("release presentation context");
        if (sdl_context) {
            if (host_SDL_GL_MakeCurrent(sdl_window, sdl_context)) fail("restore SDL context");
        }
        if (!native<decltype(&eglMakeCurrent)>("eglMakeCurrent")(display, draw, read, context)) fail("restore guest EGL binding");
    }
};

struct Presenter {
    EGLContext context = EGL_NO_CONTEXT;
    GLuint program = 0, texture = 0, vao = 0;
    GLint transfer_uniform = -1;
    int width = 0, height = 0, interval = -999;
    bool source_srgb = false, output_srgb = false;
    GLsync pending = nullptr;
};
static std::unordered_map<EGLContext, std::unique_ptr<Presenter>> presenters;
static size_t presented_frames = 0;
using PresentationPixels = std::array<std::array<unsigned char, 4>, 4>;

static void checkPresentation(const char* operation) {
    if (const auto code = gpu.glGetError()) {
        std::fprintf(stderr, "Presentation GL failure %s error=%x\n", operation, code);
        _exit(90);
    }
}
static GLuint presentationShader(GLenum type, const char* source) {
    const auto shader = gpu.glCreateShader(type);
    gpu.glShaderSource(shader, 1, &source, nullptr);
    gpu.glCompileShader(shader);
    GLint success = 0;
    gpu.glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        char log[2048]{};
        gpu.glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        std::fprintf(stderr, "Presentation shader: %s\n", log);
        _exit(90);
    }
    return shader;
}
static void presentationFence(Presenter& presenter) {
    if (presenter.pending) gpu.glDeleteSync(presenter.pending);
    presenter.pending = gpu.glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    if (!presenter.pending) fail("presentation fence");
    gpu.glFlush();
}
static void presentationTexture(Presenter& presenter, int width, int height, bool srgb) {
    if (presenter.texture) gpu.glDeleteTextures(1, &presenter.texture);
    gpu.glGenTextures(1, &presenter.texture);
    gpu.glBindTexture(GL_TEXTURE_2D, presenter.texture);
    gpu.glTexStorage2D(GL_TEXTURE_2D, 1, srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8, width, height);
    gpu.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gpu.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gpu.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gpu.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    presenter.width = width;
    presenter.height = height;
    presenter.source_srgb = srgb;
    checkPresentation("texture storage");
    presentationFence(presenter);
}
struct PresentationProgram {
    GLuint program = 0, vao = 0;
    GLint transfer_uniform = -1;
    bool output_srgb = false;
};
// Builds the copy program and VAO in the current context, which must draw to SDL's window.
static PresentationProgram presentationProgram() {
    PresentationProgram result;
    const char* vertex = R"(#version 300 es
out vec2 uv;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
})";
    const char* fragment = R"(#version 300 es
precision highp float;
uniform highp sampler2D source;
uniform int transfer;
in vec2 uv;
out vec4 color;
void main() {
    color = texture(source, uv);
    if (transfer == 1)
        color.rgb = mix(12.92 * color.rgb, 1.055 * pow(max(color.rgb, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055, greaterThan(color.rgb, vec3(0.0031308)));
    if (transfer == 2)
        color.rgb = mix(color.rgb / 12.92, pow((color.rgb + 0.055) / 1.055, vec3(2.4)), greaterThan(color.rgb, vec3(0.04045)));
})";
    const auto vs = presentationShader(GL_VERTEX_SHADER, vertex);
    const auto fs = presentationShader(GL_FRAGMENT_SHADER, fragment);
    result.program = gpu.glCreateProgram();
    gpu.glAttachShader(result.program, vs);
    gpu.glAttachShader(result.program, fs);
    gpu.glLinkProgram(result.program);
    gpu.glDeleteShader(vs);
    gpu.glDeleteShader(fs);
    GLint success = 0;
    gpu.glGetProgramiv(result.program, GL_LINK_STATUS, &success);
    if (!success) {
        char log[2048]{};
        gpu.glGetProgramInfoLog(result.program, sizeof(log), nullptr, log);
        std::fprintf(stderr, "Presentation program: %s\n", log);
        _exit(90);
    }
    gpu.glUseProgram(result.program);
    gpu.glUniform1i(gpu.glGetUniformLocation(result.program, "source"), 0);
    result.transfer_uniform = gpu.glGetUniformLocation(result.program, "transfer");
    gpu.glGenVertexArrays(1, &result.vao);
    gpu.glBindVertexArray(result.vao);
    gpu.glDisable(GL_DITHER);
    GLint encoding = 0;
    gpu.glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_BACK, GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING, &encoding);
    if (encoding != GL_LINEAR && encoding != GL_SRGB) fail("unknown SDL framebuffer encoding");
    result.output_srgb = encoding == GL_SRGB;
    return result;
}
static Presenter& preparePresenter(EGLContext guest, int width, int height, bool srgb) {
    auto& entry = presenters[guest];
    if (entry && entry->width == width && entry->height == height && entry->source_srgb == srgb) return *entry;
    GraphicsBinding saved;
    if (!entry) {
        entry = std::make_unique<Presenter>();
        EGLint attributes[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        entry->context = native<decltype(&eglCreateContext)>("eglCreateContext")(display, config, guest, attributes);
        if (!entry->context) fail("create shared presentation context");
    }
    auto& presenter = *entry;
    if (host_SDL_GL_MakeCurrent(window, presenter.context)) fail("bind presentation context");
    if (!presenter.program) {
        const auto program = presentationProgram();
        presenter.program = program.program;
        presenter.vao = program.vao;
        presenter.transfer_uniform = program.transfer_uniform;
        presenter.output_srgb = program.output_srgb;
        std::fprintf(stderr, "Created shared presenter guest=%p context=%p SDL sRGB=%d\n", guest, presenter.context,
                     presenter.output_srgb);
    }
    presentationTexture(presenter, width, height, srgb);
    saved.restore();
    return presenter;
}

static bool presentSurface(EGLSurface guest_surface, int width, int height, bool srgb,
                           int interval, bool swap, PresentationPixels* pixels = nullptr) {
    GraphicsBinding saved;
    if (!saved.context || saved.draw != guest_surface) { error = EGL_BAD_CURRENT_SURFACE; return false; }
    auto& presenter = preparePresenter(saved.context, width, height, srgb);
    if (presenter.pending) {
        gpu.glWaitSync(presenter.pending, 0, GL_TIMEOUT_IGNORED);
        gpu.glDeleteSync(presenter.pending);
        presenter.pending = nullptr;
    }
    if (saved.read != guest_surface && !native<decltype(&eglMakeCurrent)>("eglMakeCurrent")(display, saved.draw, guest_surface, saved.context)) fail("bind guest read surface for presentation");
    GLint read_framebuffer = 0, default_read_buffer = 0, texture = 0;
    gpu.glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_framebuffer);
    gpu.glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    gpu.glGetIntegerv(GL_READ_BUFFER, &default_read_buffer);
    gpu.glReadBuffer(GL_BACK);
    gpu.glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
    gpu.glBindTexture(GL_TEXTURE_2D, presenter.texture);
    gpu.glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, width, height);
    gpu.glBindTexture(GL_TEXTURE_2D, texture);
    gpu.glReadBuffer(default_read_buffer);
    gpu.glBindFramebuffer(GL_READ_FRAMEBUFFER, read_framebuffer);
    const auto copied = gpu.glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    if (!copied) fail("guest copy fence");
    gpu.glFlush();
    if (host_SDL_GL_MakeCurrent(window, presenter.context)) fail("bind SDL presenter");
    gpu.glWaitSync(copied, 0, GL_TIMEOUT_IGNORED);
    gpu.glDeleteSync(copied);
    int output_width = 0, output_height = 0;
    host_SDL_GL_GetDrawableSize(window, &output_width, &output_height);
    gpu.glViewport(0, 0, output_width, output_height);
    gpu.glUseProgram(presenter.program);
    gpu.glBindVertexArray(presenter.vao);
    gpu.glBindTexture(GL_TEXTURE_2D, presenter.texture);
    gpu.glUniform1i(presenter.transfer_uniform, srgb == presenter.output_srgb ? 0 : srgb ? 1 : 2);
    gpu.glDrawArrays(GL_TRIANGLES, 0, 3);
    if (pixels) {
        for (size_t i = 0; i < pixels->size(); ++i)
            gpu.glReadPixels((i & 1) ? output_width * 3 / 4 : output_width / 4,
                (i & 2) ? output_height * 3 / 4 : output_height / 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, (*pixels)[i].data());
    }
    checkPresentation("draw");
    if (swap) {
        if (presenter.interval != interval) {
            if (host_SDL_GL_SetSwapInterval(interval)) fail("presentation swap interval");
            presenter.interval = interval;
        }
        dave_frame_swap_begin(interval);
        auto swap_window = reinterpret_cast<int (*)(SDL_Window*)>(dlsym(sdl, "SDL_GL_SwapWindowWithResult"));
        if (swap_window) {
            if (swap_window(window)) fail("SDL_GL_SwapWindowWithResult");
        } else {
            host_SDL_ClearError();
            host_SDL_GL_SwapWindow(window);
            if (*host_SDL_GetError()) fail("SDL_GL_SwapWindow");
        }
        if (++presented_frames <= 3) std::fprintf(stderr, "Presented guest swap=%zu source=%dx%d sRGB=%d\n", presented_frames, width, height, srgb);
    }
    presentationFence(presenter);
    saved.restore();
    return true;
}

static void destroyPresenter(EGLContext guest) {
    const auto found = presenters.find(guest);
    if (found == presenters.end()) return;
    GraphicsBinding saved;
    auto& presenter = *found->second;
    if (host_SDL_GL_MakeCurrent(window, presenter.context)) fail("bind presenter for destruction");
    if (presenter.pending) gpu.glDeleteSync(presenter.pending);
    gpu.glDeleteTextures(1, &presenter.texture);
    gpu.glDeleteVertexArrays(1, &presenter.vao);
    gpu.glDeleteProgram(presenter.program);
    saved.restore();
    if (!native<decltype(&eglDestroyContext)>("eglDestroyContext")(display, presenter.context)) fail("destroy presentation context");
    presenters.erase(found);
}


// KMSDRM's swap waits for the previous page flip, which completes at the vblank after the GPU
// finishes that frame, so a render thread that also swaps cannot overlap its next frame with the
// GPU and the flip. This thread owns the window: the render thread copies each frame into one of
// three shared textures and returns, keeping at most one frame queued.
struct AsyncPresentation {
    std::thread worker;
    std::mutex mutex;
    std::condition_variable changed;
    EGLContext guest = EGL_NO_CONTEXT, context = EGL_NO_CONTEXT;
    GLuint textures[3]{};
    GLsync copied[3]{}, drawn[3]{};
    int width = 0, height = 0, interval = 1, pending = -1, drawing = -1;
    unsigned next = 0;
    bool source_srgb = false, stop = false, ready = false;
};
static std::unique_ptr<AsyncPresentation> async_presentation;
// Measured on SDL's KMSDRM backend; DAVE_PRESENT_THREAD=0 or 1 overrides.
static bool asyncPresentationEnabled() {
    static const bool enabled = [] {
        if (const char* value = std::getenv("DAVE_PRESENT_THREAD"))
            return std::strcmp(value, "0") != 0;
        const char* driver = host_SDL_GetCurrentVideoDriver();
        return driver && !std::strcmp(driver, "KMSDRM");
    }();
    return enabled;
}

static void asyncPresentationLoop(AsyncPresentation* p) {
    if (host_SDL_GL_MakeCurrent(window, p->context)) fail("bind presentation thread context");
    const auto program = presentationProgram();
    gpu.glGenTextures(3, p->textures);
    for (auto texture : p->textures) {
        gpu.glBindTexture(GL_TEXTURE_2D, texture);
        gpu.glTexStorage2D(GL_TEXTURE_2D, 1, p->source_srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8, p->width, p->height);
        gpu.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gpu.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        gpu.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gpu.glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    checkPresentation("presentation thread textures");
    // The render thread copies into these textures from its own context.
    auto created = gpu.glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    gpu.glFlush();
    gpu.glWaitSync(created, 0, GL_TIMEOUT_IGNORED);
    gpu.glDeleteSync(created);
    {
        std::lock_guard<std::mutex> lock(p->mutex);
        p->ready = true;
    }
    p->changed.notify_all();
    std::fprintf(stderr, "Presentation thread ready source=%dx%d sRGB=%d output_sRGB=%d\n", p->width, p->height,
                 p->source_srgb, program.output_srgb);
    int interval = -999;
    auto swap_window = reinterpret_cast<int (*)(SDL_Window*)>(dlsym(sdl, "SDL_GL_SwapWindowWithResult"));
    for (;;) {
        int slot, wanted;
        GLsync copy;
        {
            std::unique_lock<std::mutex> lock(p->mutex);
            p->changed.wait(lock, [p] { return p->pending >= 0 || p->stop; });
            if (p->pending < 0)
                break;
            slot = p->pending;
            p->pending = -1;
            p->drawing = slot;
            copy = p->copied[slot];
            p->copied[slot] = nullptr;
            wanted = p->interval;
        }
        p->changed.notify_all();
        gpu.glWaitSync(copy, 0, GL_TIMEOUT_IGNORED);
        gpu.glDeleteSync(copy);
        int output_width = 0, output_height = 0;
        host_SDL_GL_GetDrawableSize(window, &output_width, &output_height);
        gpu.glViewport(0, 0, output_width, output_height);
        gpu.glUseProgram(program.program);
        gpu.glBindVertexArray(program.vao);
        gpu.glActiveTexture(GL_TEXTURE0);
        gpu.glBindTexture(GL_TEXTURE_2D, p->textures[slot]);
        gpu.glUniform1i(program.transfer_uniform,
                        p->source_srgb == program.output_srgb ? 0 : p->source_srgb ? 1 : 2);
        gpu.glDrawArrays(GL_TRIANGLES, 0, 3);
        checkPresentation("presentation thread draw");
        const auto drawn = gpu.glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        if (!drawn) fail("presentation thread fence");
        {
            std::lock_guard<std::mutex> lock(p->mutex);
            p->drawn[slot] = drawn;
            p->drawing = -1;
        }
        p->changed.notify_all();
        if (interval != wanted) {
            if (host_SDL_GL_SetSwapInterval(wanted)) fail("presentation thread swap interval");
            interval = wanted;
        }
        dave_frame_swap_begin(wanted);
        if (swap_window) {
            if (swap_window(window)) fail("presentation thread swap");
        } else {
            host_SDL_ClearError();
            host_SDL_GL_SwapWindow(window);
            if (*host_SDL_GetError()) fail("presentation thread swap");
        }
        dave_frame_presented();
    }
    gpu.glFinish();
    for (auto& fence : p->drawn)
        if (fence) gpu.glDeleteSync(fence);
    for (auto& fence : p->copied)
        if (fence) gpu.glDeleteSync(fence);
    gpu.glDeleteTextures(3, p->textures);
    gpu.glDeleteVertexArrays(1, &program.vao);
    gpu.glDeleteProgram(program.program);
    if (host_SDL_GL_MakeCurrent(nullptr, nullptr)) fail("release presentation thread context");
}

static void stopAsyncPresentation() {
    if (!async_presentation)
        return;
    auto& p = *async_presentation;
    {
        std::lock_guard<std::mutex> lock(p.mutex);
        p.stop = true;
    }
    p.changed.notify_all();
    p.worker.join();
    if (!native<decltype(&eglDestroyContext)>("eglDestroyContext")(display, p.context)) fail("destroy presentation thread context");
    async_presentation.reset();
}

static AsyncPresentation& asyncPresentation(EGLContext guest, int width, int height, bool srgb) {
    if (async_presentation && (async_presentation->guest != guest || async_presentation->width != width ||
                               async_presentation->height != height || async_presentation->source_srgb != srgb))
        stopAsyncPresentation();
    if (!async_presentation) {
        async_presentation = std::make_unique<AsyncPresentation>();
        auto& p = *async_presentation;
        p.guest = guest;
        p.width = width;
        p.height = height;
        p.source_srgb = srgb;
        EGLint attributes[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        p.context = native<decltype(&eglCreateContext)>("eglCreateContext")(display, config, guest, attributes);
        if (!p.context) fail("create presentation thread context");
        p.worker = std::thread(asyncPresentationLoop, &p);
        std::unique_lock<std::mutex> lock(p.mutex);
        p.changed.wait(lock, [&p] { return p.ready; });
    }
    return *async_presentation;
}

// Runs on the guest's render thread with its context and pbuffer current.
static bool presentSurfaceAsync(EGLSurface guest_surface, int width, int height, bool srgb, int interval) {
    const auto context = native<decltype(&eglGetCurrentContext)>("eglGetCurrentContext")();
    if (!context || native<decltype(&eglGetCurrentSurface)>("eglGetCurrentSurface")(EGL_DRAW) != guest_surface) {
        error = EGL_BAD_CURRENT_SURFACE;
        return false;
    }
    const auto read = native<decltype(&eglGetCurrentSurface)>("eglGetCurrentSurface")(EGL_READ);
    if (read != guest_surface &&
        !native<decltype(&eglMakeCurrent)>("eglMakeCurrent")(display, guest_surface, guest_surface, context))
        fail("bind guest read surface for presentation");
    auto& p = asyncPresentation(context, width, height, srgb);
    int slot;
    GLsync reuse;
    {
        std::unique_lock<std::mutex> lock(p.mutex);
        p.changed.wait(lock, [&p] { return p.pending < 0; });
        slot = int(p.next++ % 3);
        if (slot == p.drawing)
            slot = int(p.next++ % 3);
        reuse = p.drawn[slot];
        p.drawn[slot] = nullptr;
    }
    if (reuse) {
        gpu.glWaitSync(reuse, 0, GL_TIMEOUT_IGNORED);
        gpu.glDeleteSync(reuse);
    }
    GLint read_framebuffer = 0, default_read_buffer = 0, texture = 0, active = 0;
    gpu.glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_framebuffer);
    gpu.glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    gpu.glGetIntegerv(GL_READ_BUFFER, &default_read_buffer);
    gpu.glReadBuffer(GL_BACK);
    gpu.glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    gpu.glActiveTexture(GL_TEXTURE0);
    gpu.glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
    gpu.glBindTexture(GL_TEXTURE_2D, p.textures[slot]);
    gpu.glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, width, height);
    gpu.glBindTexture(GL_TEXTURE_2D, texture);
    gpu.glActiveTexture(active);
    gpu.glReadBuffer(default_read_buffer);
    gpu.glBindFramebuffer(GL_READ_FRAMEBUFFER, read_framebuffer);
    const auto copied = gpu.glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    if (!copied) fail("guest copy fence");
    gpu.glFlush();
    {
        std::lock_guard<std::mutex> lock(p.mutex);
        p.copied[slot] = copied;
        p.interval = interval;
        p.pending = slot;
    }
    if (read != guest_surface &&
        !native<decltype(&eglMakeCurrent)>("eglMakeCurrent")(display, guest_surface, read, context))
        fail("restore guest read surface after presentation");
    p.changed.notify_all();
    return true;
}
