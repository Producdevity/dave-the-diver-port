#pragma once

class ReflectedConstructor : public jnivm::Object {
public:
    std::shared_ptr<jnivm::Class> owner;
    std::shared_ptr<jnivm::Method> factory;
};
static jmethodID (*original_from_reflected_method)(JNIEnv*, jobject);
static jobject (*original_to_reflected_method)(JNIEnv*, jclass, jmethodID, jboolean);

static std::vector<std::string> methodTypes(const std::string& signature) {
    if (signature.empty()) return {};
    if (signature.front() != '(') throw std::invalid_argument("Invalid method descriptor");
    std::vector<std::string> result;
    size_t offset = 1;
    while (signature.at(offset) != ')') {
        const size_t start = offset;
        descriptorType(signature, offset, false);
        result.push_back(signature.substr(start, offset - start));
        if (result.back().back() == 'V') throw std::invalid_argument("Void parameter");
    }
    const size_t start = ++offset;
    descriptorType(signature, offset, false);
    result.push_back(signature.substr(start, offset - start));
    if (result.back().size() > 1 && result.back().back() == 'V') throw std::invalid_argument("Void array");
    if (offset != signature.size()) throw std::invalid_argument("Trailing method descriptor");
    for (auto& type : result) std::replace(type.begin(), type.end(), '.', '/');
    return result;
}

static bool referenceType(const std::string& type) { return type.front() == '[' || type.front() == 'L'; }
static bool reflectionAssignable(jnivm::ENV* env, const std::string& from, const std::string& to) {
    if (from == to) return true;
    if (!referenceType(from) || !referenceType(to)) return false;
    if (to == "Ljava/lang/Object;") return true;
    if (from.front() == '[') {
        if (to == "Ljava/lang/Cloneable;" || to == "Ljava/io/Serializable;") return true;
        if (to.front() != '[') return false;
        return reflectionAssignable(env, from.substr(1), to.substr(1));
    }
    if (to.front() == '[') return false;
    auto source = env->GetClass(from.substr(1, from.size() - 2).c_str());
    auto target = env->GetClass(to.substr(1, to.size() - 2).c_str());
    return env->GetJNIEnv()->IsAssignableFrom(reinterpret_cast<jclass>(source.get()), reinterpret_cast<jclass>(target.get()));
}

static float reflectionScore(jnivm::ENV* env, const std::vector<std::string>& actual, const std::vector<std::string>& requested) {
    if (requested.empty()) return 0.1f;
    if (actual.size() != requested.size()) return 0;
    float score = 1;
    for (size_t i = 0; i < actual.size(); ++i) {
        if (actual[i] == requested[i]) continue;
        if (reflectionAssignable(env, actual[i], requested[i])) score *= 0.5f;
        else if (reflectionAssignable(env, requested[i], actual[i])) score *= 0.1f;
        else return 0;
    }
    return score;
}

static bool constructorFactory(jnivm::Class* owner, jnivm::Method* method) {
    return method && method->name == "<init>" && method->_static && method->nativehandle &&
        method->signature.substr(method->signature.find(')') + 1) == "L" + owner->nativeprefix + ";";
}
static std::shared_ptr<ReflectedConstructor> reflectConstructor(jnivm::ENV* env, std::shared_ptr<jnivm::Class> owner,
                                                              std::shared_ptr<jnivm::Method> factory) {
    auto result = std::make_shared<ReflectedConstructor>();
    result->clazz = env->GetClass("java/lang/reflect/Constructor");
    result->owner = std::move(owner);
    result->factory = std::move(factory);
    return result;
}

static void hookConstructorReflection(JNINativeInterface& table) {
    table.FromReflectedMethod = [](JNIEnv* jni, jobject object) -> jmethodID {
        auto env = jnivm::ENV::FromJNIEnv(jni);
        auto value = jnivm::JNITypes<std::shared_ptr<jnivm::Object>>::JNICast(env, object);
        if (auto constructor = std::dynamic_pointer_cast<ReflectedConstructor>(value))
            return reinterpret_cast<jmethodID>(constructor->factory.get());
        return original_from_reflected_method(jni, object);
    };
    table.ToReflectedMethod = [](JNIEnv* jni, jclass type, jmethodID id, jboolean is_static) -> jobject {
        auto method = reinterpret_cast<jnivm::Method*>(id);
        if (!method || method->name != "<init>") return original_to_reflected_method(jni, type, id, is_static);
        auto env = jnivm::ENV::FromJNIEnv(jni);
        auto owner = jnivm::JNITypes<std::shared_ptr<jnivm::Class>>::JNICast(env, type);
        if (!owner || is_static || !constructorFactory(owner.get(), method)) return nullptr;
        std::shared_ptr<jnivm::Method> factory;
        {
            std::lock_guard<std::mutex> lock(owner->mtx);
            for (auto& candidate : owner->methods) if (candidate.get() == method) factory = candidate;
        }
        if (!factory) return nullptr;
        return jnivm::JNITypes<std::shared_ptr<ReflectedConstructor>>::ToJNIType(env, reflectConstructor(env, owner, factory));
    };
}

static void registerConstructorReflection(jnivm::ENV* env) {
    auto type = env->GetClass<ReflectedConstructor>("java/lang/reflect/Constructor");
    type->HookInstanceFunction(env, "getDeclaringClass", [](ReflectedConstructor* self) { return self->owner; });
    type->HookInstanceFunction(env, "getModifiers", [](ReflectedConstructor*) -> jint { return 1; });
    type->HookInstanceFunction(env, "getName", [](ReflectedConstructor* self) {
        auto name = self->owner->nativeprefix;
        std::replace(name.begin(), name.end(), '/', '.');
        return std::make_shared<jnivm::String>(name);
    });
    type->HookInstanceFunction(env, "getParameterTypes", [](jnivm::ENV* e, ReflectedConstructor* self) {
        auto types = methodTypes(self->factory->signature);
        auto result = std::make_shared<jnivm::Array<jnivm::Class>>(types.size() - 1);
        for (size_t i = 0; i + 1 < types.size(); ++i) {
            size_t offset = 0;
            (*result)[i] = e->GetClass(descriptorType(types[i], offset, false).c_str());
        }
        return result;
    });
    env->GetClass("com/unity3d/player/ReflectionHelper")->Hook(env, "getConstructorID",
        [](jnivm::ENV* e, std::shared_ptr<jnivm::Class> owner, std::shared_ptr<jnivm::String> signature) -> std::shared_ptr<ReflectedConstructor> {
            if (!owner || !signature) { javaError(e, "java/lang/NullPointerException", "null constructor lookup"); return nullptr; }
            std::fprintf(stderr, "ReflectionHelper constructor %s %s\n", owner->nativeprefix.c_str(), signature->c_str());
            std::shared_ptr<jnivm::Method> selected;
            float best = 0;
            try {
                auto requested = methodTypes(*signature);
                std::vector<std::shared_ptr<jnivm::Method>> methods;
                { std::lock_guard<std::mutex> lock(owner->mtx); methods = owner->methods; }
                for (auto& method : methods) {
                    if (!constructorFactory(owner.get(), method.get())) continue;
                    auto actual = methodTypes(method->signature);
                    actual.back() = "V";
                    float score = reflectionScore(e, actual, requested);
                    if (score > best) { best = score; selected = method; }
                    if (score == 1) break;
                }
            } catch (const std::invalid_argument&) {} catch (const std::out_of_range&) {}
            if (selected) return reflectConstructor(e, owner, selected);
            javaError(e, "java/lang/NoSuchMethodError", "<init>" + *signature + " in class " + owner->nativeprefix);
            return nullptr;
        });
}
