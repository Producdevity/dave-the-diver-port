#pragma once
static std::shared_ptr<jnivm::String> throwableText(std::shared_ptr<jnivm::Throwable> value) {
    std::string text;
    if (value) {
        auto type = value->clazz.lock();
        text = type ? type->nativeprefix : "java/lang/Throwable";
        std::replace(text.begin(), text.end(), '/', '.');
        if (value->except) {
            try { std::rethrow_exception(value->except); }
            catch (const std::exception& error) { text += ": "; text += error.what(); }
            catch (...) { text += ": native exception"; }
        }
    }
    return std::make_shared<jnivm::String>(text);
}
static void registerAndroidLog(jnivm::ENV* env) {
    env->GetClass("android/util/Log")->Hook(env, "getStackTraceString", [](std::shared_ptr<jnivm::Throwable> value) { return throwableText(value); });
}
