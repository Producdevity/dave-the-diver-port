#pragma once

class ContentResolver : public jnivm::Object {};
static std::shared_ptr<ContentResolver> content_resolver;

static void registerContentResolver(jnivm::ENV* env) {
    auto type = env->GetClass<ContentResolver>("android/content/ContentResolver");
    content_resolver = std::make_shared<ContentResolver>();
    content_resolver->clazz = type;
    env->GetClass("android/content/Context")->HookInstanceFunction(env, "getContentResolver", [] {
        return content_resolver;
    });
    auto secure = env->GetClass("android/provider/Settings$Secure");
    secure->HookGetterFunction(env, "ANDROID_ID", [] { return std::make_shared<jnivm::String>("android_id"); });
    secure->Hook(env, "getString", [](jnivm::ENV* e, std::shared_ptr<ContentResolver> resolver,
                                    std::shared_ptr<jnivm::String> name) -> std::shared_ptr<jnivm::String> {
        if (!resolver) {
            javaError(e, "java/lang/NullPointerException", "null ContentResolver");
            return nullptr;
        }
        std::fprintf(stderr, "Settings.Secure[%s]: absent (no Android settings provider)\n", name ? name->c_str() : "null");
        return nullptr;
    });
}
