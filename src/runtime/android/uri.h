#pragma once

class Uri : public jnivm::Object {
public:
    std::shared_ptr<jnivm::String> encoded;
};

static std::vector<jchar> uriUnits(jnivm::ENV* env, jnivm::String* text) {
    auto jni = env->GetJNIEnv();
    auto value = reinterpret_cast<jstring>(text);
    std::vector<jchar> result(jni->GetStringLength(value));
    jni->GetStringRegion(value, 0, result.size(), result.data());
    return result;
}

static std::shared_ptr<jnivm::String> uriString(jnivm::ENV* env, const std::vector<jchar>& units) {
    auto jni = env->GetJNIEnv();
    auto local = jni->NewString(units.data(), units.size());
    auto result = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env, local);
    jni->DeleteLocalRef(local);
    return result;
}

static std::shared_ptr<jnivm::String> encodeUri(jnivm::ENV* env, std::shared_ptr<jnivm::String> text, bool path = false) {
    if (!text) return nullptr;
    const auto bytes = utf8Bytes(env, text.get());
    const char hex[] = "0123456789ABCDEF";
    std::string result;
    for (jsize i = 0; i < bytes->getSize(); ++i) {
        const unsigned char c = bytes->getArray()[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            (c && std::strchr("_-!.~'()*", c)) || (path && c == '/')) result += c;
        else { result += '%'; result += hex[c >> 4]; result += hex[c & 15]; }
    }
    return std::make_shared<jnivm::String>(result);
}

static std::shared_ptr<jnivm::String> decodeUri(jnivm::ENV* env, std::shared_ptr<jnivm::String> text) {
    if (!text) return nullptr;
    const auto input = uriUnits(env, text.get());
    std::vector<jchar> output;
    std::vector<unsigned char> bytes;
    auto flush = [&]() {
        if (bytes.empty()) return true;
        const jchar* units = nullptr;
        size_t count = 0;
        std::unique_ptr<void, void (*)(void*)> decoded(dave_string_from_utf8(bytes.data(), bytes.size(), &units, &count), dave_string_destroy);
        if (!decoded) { javaError(env, "java/lang/OutOfMemoryError", "cannot decode URI bytes"); return false; }
        output.insert(output.end(), units, units + count);
        bytes.clear();
        return true;
    };
    for (size_t i = 0; i < input.size();) {
        const jchar c = input[i++];
        if (c != '%') {
            if (!flush()) return nullptr;
            output.push_back(c);
            continue;
        }
        unsigned char byte = 0;
        for (unsigned digit = 0; digit < 2; ++digit) {
            if (i == input.size()) {
                if (!flush()) return nullptr;
                output.push_back(0xfffd);
                return uriString(env, output);
            }
            const jchar h = input[i++];
            const int value = h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : -1;
            if (value < 0) {
                if (!flush()) return nullptr;
                output.push_back(0xfffd);
                break;
            }
            byte = static_cast<unsigned char>((byte << 4) | value);
        }
        // Android UriCodec retains the partial byte after an invalid hex digit.
        bytes.push_back(byte);
    }
    if (!flush()) return nullptr;
    return uriString(env, output);
}

static std::shared_ptr<Uri> parseUri(jnivm::ENV* env, std::shared_ptr<jnivm::String> text) {
    if (!text) { javaError(env, "java/lang/NullPointerException", "null URI"); return nullptr; }
    auto result = std::make_shared<Uri>();
    result->clazz = env->GetClass("android/net/Uri");
    result->encoded = std::move(text);
    return result;
}

static void registerUri(jnivm::ENV* env) {
    auto type = env->GetClass<Uri>("android/net/Uri");
    type->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object")}; };
    type->Hook(env, "parse", &parseUri);
    type->Hook(env, "encode", [](jnivm::ENV* e, std::shared_ptr<jnivm::String> text) { return encodeUri(e, std::move(text)); });
    type->Hook(env, "decode", &decodeUri);
    type->HookInstanceFunction(env, "toString", [](Uri* self) { return self->encoded; });
    type->HookInstanceFunction(env, "isRelative", [](jnivm::ENV* e, Uri* self) -> jboolean {
        const auto units = uriUnits(e, self->encoded.get());
        return std::find(units.begin(), units.end(), ':') == units.end();
    });
    type->Hook(env, "fromFile", [](jnivm::ENV* e, std::shared_ptr<File> file) -> std::shared_ptr<Uri> {
        if (!file) { javaError(e, "java/lang/NullPointerException", "null URI file"); return nullptr; }
        std::string absolute = file->path;
        if (absolute.empty() || absolute.front() != '/') {
            std::unique_ptr<char, void (*)(void*)> cwd(getcwd(nullptr, 0), free);
            if (!cwd) { javaError(e, "java/lang/IllegalStateException", std::strerror(errno)); return nullptr; }
            absolute = std::string(cwd.get()) + (absolute.empty() ? "" : "/" + absolute);
        }
        const jchar* units = nullptr;
        size_t count = 0;
        std::unique_ptr<void, void (*)(void*)> decoded(dave_string_from_utf8(absolute.data(), absolute.size(), &units, &count), dave_string_destroy);
        if (!decoded) { javaError(e, "java/lang/OutOfMemoryError", "cannot decode URI file path"); return nullptr; }
        auto path = encodeUri(e, uriString(e, std::vector<jchar>(units, units + count)), true);
        return parseUri(e, std::make_shared<jnivm::String>("file://" + std::string(*path)));
    });
}
