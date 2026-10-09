#pragma once

class SurfaceTexture : public jnivm::Object {};
class TextureFrameListener : public virtual jnivm::Object {};
class TextureFrameProxy : public InterfaceProxy, public TextureFrameListener {};
static void registerVideoSurfaceTypes(jnivm::ENV* env) {
    env->GetClass<SurfaceTexture>("android/graphics/SurfaceTexture")->baseclasses = [](jnivm::ENV* e) {
        return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object")};
    };
    const char* name = "android/graphics/SurfaceTexture$OnFrameAvailableListener";
    registerInterfaceProxy<TextureFrameListener, TextureFrameProxy>(env, name, "com/portmaster/runtime/TextureFrameProxy");
    env->GetClass(name)->HookInstanceFunction(env, "onFrameAvailable", [](jnivm::ENV* e, TextureFrameListener* self, std::shared_ptr<SurfaceTexture> texture) {
        auto arguments = std::make_shared<jnivm::Array<jnivm::Object>>(1);
        (*arguments)[0] = std::move(texture);
        invokeProxy(e, dynamic_cast<InterfaceProxy*>(self), "android/graphics/SurfaceTexture$OnFrameAvailableListener", "onFrameAvailable", "(Landroid/graphics/SurfaceTexture;)V", arguments);
    });
}
