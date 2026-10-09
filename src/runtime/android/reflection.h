#pragma once
#include <condition_variable>

class UnityProxyLifecycle {
    std::mutex mutex;
    std::condition_variable idle;
    uint64_t generation = 0;
    uint64_t calls = 0;
public:
    uint64_t current() {
        std::lock_guard<std::mutex> lock(mutex);
        return generation;
    }
    bool begin(jlong launch) {
        std::lock_guard<std::mutex> lock(mutex);
        if (static_cast<uint64_t>(launch) != generation) return false;
        ++calls;
        return true;
    }
    bool end() {
        std::lock_guard<std::mutex> lock(mutex);
        if (!calls) return false;
        if (!--calls) idle.notify_all();
        return true;
    }
    void finishLaunch() {
        std::unique_lock<std::mutex> lock(mutex);
        ++generation;
        idle.wait(lock, [&] { return calls == 0; });
    }
};
static UnityProxyLifecycle unity_proxy_lifecycle;

static jint identityHash(jnivm::Object* object) {
    const auto address = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(object));
    return static_cast<jint>(static_cast<uint32_t>(address ^ (address >> 32)));
}
static std::shared_ptr<jnivm::String> throwableMessage(jnivm::Throwable* self) {
    if (!self->except) return nullptr;
    try { std::rethrow_exception(self->except); }
    catch (const std::exception& error) { return std::make_shared<jnivm::String>(error.what()); }
    catch (...) { return nullptr; }
}

struct ReflectedDeclaration {
    std::shared_ptr<jnivm::Class> owner;
    jint modifiers;
};
static std::mutex reflection_mutex;
static std::map<jnivm::Method*, ReflectedDeclaration> reflected_declarations;

static ReflectedDeclaration declaration(jnivm::Method* method) {
    std::lock_guard<std::mutex> lock(reflection_mutex);
    auto found = reflected_declarations.find(method);
    if (found == reflected_declarations.end()) {
        std::fprintf(stderr, "UNIMPLEMENTED reflection declaration %s %s\n", method->name.c_str(), method->signature.c_str());
        _exit(91);
    }
    return found->second;
}
static std::string descriptorType(const std::string& signature, size_t& offset, bool display) {
    const size_t start = offset;
    while (signature.at(offset) == '[') ++offset;
    const size_t arrays = offset - start;
    char type = signature.at(offset++);
    std::string name;
    switch (type) {
        case 'V': name = "void"; break;
        case 'Z': name = "boolean"; break;
        case 'B': name = "byte"; break;
        case 'C': name = "char"; break;
        case 'S': name = "short"; break;
        case 'I': name = "int"; break;
        case 'J': name = "long"; break;
        case 'F': name = "float"; break;
        case 'D': name = "double"; break;
        case 'L': {
            auto end = signature.find(';', offset);
            if (end == std::string::npos) throw std::invalid_argument("Invalid JNI object descriptor");
            name = signature.substr(offset, end - offset);
            offset = end + 1;
            break;
        }
        default: throw std::invalid_argument("Invalid JNI descriptor");
    }
    if (display) {
        std::replace(name.begin(), name.end(), '/', '.');
        for (size_t i = 0; i < arrays; ++i) name += "[]";
    } else if (arrays) name = signature.substr(start, offset - start);
    return name;
}

#include "constructor_reflection.h"
#include "member_reflection.h"

static void registerReflection(jnivm::ENV* env) {
    registerConstructorReflection(env);
    registerMemberReflection(env);
    auto helper = env->GetClass("com/unity3d/player/ReflectionHelper");
    helper->Hook(env, "beginProxyCall", [](jlong launch) -> jboolean { return unity_proxy_lifecycle.begin(launch); });
    helper->Hook(env, "endProxyCall", [](jnivm::ENV* e) {
        if (!unity_proxy_lifecycle.end()) javaError(e, "java/lang/IllegalStateException", "unbalanced Unity proxy call");
    });
    helper->Hook(env, "endUnityLaunch", []() {
        std::fprintf(stderr, "ReflectionHelper.endUnityLaunch: waiting for proxy calls\n");
        unity_proxy_lifecycle.finishLaunch();
        std::fprintf(stderr, "ReflectionHelper.endUnityLaunch: proxy calls drained\n");
    });
    auto object = env->GetClass("java/lang/Object");
    auto system = env->GetClass("java/lang/System");
    system->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object")}; };
    system->Hook(env, "identityHashCode", [](std::shared_ptr<jnivm::Object> value) -> jint {
        return identityHash(value.get());
    });
    object->HookInstanceFunction(env, "getClass", [](jnivm::ENV* e, jnivm::Object* self) { return self->getClassInternal(e); });
    object->HookInstanceFunction(env, "hashCode", &identityHash);
    object->HookInstanceFunction(env, "equals", [](jnivm::Object* self, std::shared_ptr<jnivm::Object> other) -> jboolean { return self == other.get(); });
    object->HookInstanceFunction(env, "toString", [](jnivm::ENV* e, jnivm::Object* self) {
        auto type = self->getClassInternal(e);
        std::string name = type->nativeprefix;
        std::replace(name.begin(), name.end(), '/', '.');
        auto jni = e->GetJNIEnv();
        auto hash = jni->CallIntMethod(reinterpret_cast<jobject>(self), jni->GetMethodID(reinterpret_cast<jclass>(e->GetClass("java/lang/Object").get()), "hashCode", "()I"));
        char suffix[10];
        std::snprintf(suffix, sizeof(suffix), "@%x", static_cast<unsigned>(hash));
        return std::make_shared<jnivm::String>(name + suffix);
    });
    env->GetClass("java/lang/String")->HookInstanceFunction(env, "toString", [](jnivm::String* self) { return std::static_pointer_cast<jnivm::String>(self->shared_from_this()); });
    auto throwable = env->GetClass<jnivm::Throwable>("java/lang/Throwable");
    throwable->HookInstanceFunction(env, "getMessage", &throwableMessage);
    throwable->HookInstanceFunction(env, "getLocalizedMessage", &throwableMessage);
    throwable->HookInstanceFunction(env, "toString", [](jnivm::ENV* e, jnivm::Throwable* self) {
        auto name = self->getClassInternal(e)->nativeprefix;
        std::replace(name.begin(), name.end(), '/', '.');
        if (auto message = throwableMessage(self)) name += ": " + *message;
        return std::make_shared<jnivm::String>(name);
    });
    auto method = env->GetClass("java/lang/reflect/Method");
    method->HookInstanceFunction(env, "getName", [](jnivm::Method* self) { return std::make_shared<jnivm::String>(self->name); });
    method->HookInstanceFunction(env, "getDeclaringClass", [](jnivm::Method* self) { return declaration(self).owner; });
    method->HookInstanceFunction(env, "getModifiers", [](jnivm::Method* self) { return declaration(self).modifiers; });
    method->HookInstanceFunction(env, "getParameterTypes", [](jnivm::ENV* e, jnivm::Method* self) {
        std::vector<std::shared_ptr<jnivm::Class>> types;
        size_t offset = 1;
        while (self->signature.at(offset) != ')') types.push_back(e->GetClass(descriptorType(self->signature, offset, false).c_str()));
        auto result = std::make_shared<jnivm::Array<jnivm::Class>>(types.size());
        for (size_t i = 0; i < types.size(); ++i) (*result)[i] = types[i];
        return result;
    });
    method->HookInstanceFunction(env, "getReturnType", [](jnivm::ENV* e, jnivm::Method* self) {
        size_t offset = self->signature.find(')') + 1;
        return e->GetClass(descriptorType(self->signature, offset, false).c_str());
    });
    method->HookInstanceFunction(env, "toString", [](jnivm::Method* self) {
        auto declared = declaration(self);
        std::string text;
        if (declared.modifiers & 1) text += "public ";
        if (declared.modifiers & 8) text += "static ";
        if (declared.modifiers & 1024) text += "abstract ";
        size_t offset = self->signature.find(')') + 1;
        text += descriptorType(self->signature, offset, true) + " ";
        std::string owner = declared.owner->nativeprefix;
        std::replace(owner.begin(), owner.end(), '/', '.');
        text += owner + "." + self->name + "(";
        offset = 1;
        while (self->signature.at(offset) != ')') {
            if (offset > 1) text += ",";
            text += descriptorType(self->signature, offset, true);
        }
        return std::make_shared<jnivm::String>(text + ")");
    });
    env->GetClass("java/lang/Class")->HookInstanceFunction(env, "getName", [](jnivm::Object* self) {
        std::string name = dynamic_cast<jnivm::Class&>(*self).nativeprefix;
        std::replace(name.begin(), name.end(), '/', '.');
        return std::make_shared<jnivm::String>(name);
    });
    env->GetClass("java/lang/Class")->HookInstanceFunction(env, "isArray", [](jnivm::Object* self) -> jboolean {
        const auto& name = dynamic_cast<jnivm::Class&>(*self).nativeprefix;
        return !name.empty() && name.front() == '[';
    });
}
