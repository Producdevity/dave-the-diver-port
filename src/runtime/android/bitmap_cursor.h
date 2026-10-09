#pragma once
#include <cmath>

class BitmapConfig : public jnivm::Object {};
class Bitmap : public jnivm::Object {
public:
    jint width = 0, height = 0;
    std::vector<uint32_t> pixels;
};
class PointerIcon : public jnivm::Object {
public:
    std::shared_ptr<Bitmap> bitmap;
    jfloat x = 0, y = 0;
};
static auto pointer_backend = dave_graphics_pointer;

static void registerBitmapCursor(jnivm::ENV* env) {
    auto config_type = env->GetClass<BitmapConfig>("android/graphics/Bitmap$Config");
    auto config = std::make_shared<BitmapConfig>();
    config->clazz = config_type;
    config_type->HookGetterFunction(env, "ARGB_8888", [config] { return config; });
    auto bitmap_type = env->GetClass<Bitmap>("android/graphics/Bitmap");
    bitmap_type->Hook(env, "createBitmap", [config](jnivm::ENV* e, std::shared_ptr<jnivm::Array<jint>> colors, jint width, jint height, std::shared_ptr<BitmapConfig> format) -> std::shared_ptr<Bitmap> {
        if (!colors || !format) { javaError(e, "java/lang/NullPointerException", "bitmap colors and config are required"); return nullptr; }
        if (width <= 0 || height <= 0 || int64_t(width) * height > colors->getSize()) {
            javaError(e, "java/lang/IllegalArgumentException", "bitmap dimensions exceed color array"); return nullptr;
        }
        if (format != config) { javaError(e, "java/lang/UnsupportedOperationException", "bitmap format"); return nullptr; }
        try {
            auto value = std::make_shared<Bitmap>();
            value->clazz = e->GetClass("android/graphics/Bitmap");
            value->width = width; value->height = height;
            auto begin = static_cast<jint*>(colors->getArray());
            value->pixels.assign(begin, begin + size_t(width) * height);
            std::fprintf(stderr, "Bitmap.createBitmap ARGB_8888 %dx%d\n", width, height);
            return value;
        } catch (const std::bad_alloc&) {
            javaError(e, "java/lang/OutOfMemoryError", "bitmap allocation"); return nullptr;
        }
    });
    bitmap_type->HookInstanceFunction(env, "getWidth", [](Bitmap* self) { return self->width; });
    bitmap_type->HookInstanceFunction(env, "getHeight", [](Bitmap* self) { return self->height; });
    auto icon_type = env->GetClass<PointerIcon>("android/view/PointerIcon");
    icon_type->Hook(env, "create", [](jnivm::ENV* e, std::shared_ptr<Bitmap> bitmap, jfloat x, jfloat y) -> std::shared_ptr<PointerIcon> {
        if (!bitmap || !std::isfinite(x) || !std::isfinite(y) || x < 0 || y < 0 || x >= bitmap->width || y >= bitmap->height) {
            javaError(e, "java/lang/IllegalArgumentException", "pointer hotspot outside bitmap"); return nullptr;
        }
        auto value = std::make_shared<PointerIcon>();
        value->clazz = e->GetClass("android/view/PointerIcon");
        value->bitmap = bitmap; value->x = x; value->y = y;
        return value;
    });
    auto view_type = env->GetClass("android/view/View");
    view_type->HookInstanceFunction(env, "getPointerIcon", [](View* self) { std::lock_guard<std::mutex> lock(self->mutex); return self->pointer_icon; });
    view_type->HookInstanceFunction(env, "setPointerIcon", [](View* self, std::shared_ptr<PointerIcon> icon) {
        { std::lock_guard<std::mutex> lock(self->mutex); self->pointer_icon = icon; }
        ui_jobs.invoke([icon] {
            const auto bitmap = icon ? icon->bitmap : nullptr;
            if (!pointer_backend(bitmap ? bitmap->pixels.data() : nullptr, bitmap ? bitmap->width : 0,
                                 bitmap ? bitmap->height : 0, icon ? int(icon->x) : 0, icon ? int(icon->y) : 0)) {
                std::fprintf(stderr, "Firmware cursor update failed\n"); _exit(90);
            }
        });
    });
}
