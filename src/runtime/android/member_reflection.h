#pragma once

static std::map<jnivm::Field*, ReflectedDeclaration> reflected_field_declarations;
static ReflectedDeclaration fieldDeclaration(jnivm::Field* field) {
    std::lock_guard<std::mutex> lock(reflection_mutex);
    auto found = reflected_field_declarations.find(field);
    if (found == reflected_field_declarations.end()) {
        std::fprintf(stderr, "UNIMPLEMENTED reflection declaration %s %s\n", field->name.c_str(), field->type.c_str());
        _exit(91);
    }
    return found->second;
}
static std::shared_ptr<jnivm::Class> reflectionSuperclass(jnivm::ENV* env, const std::shared_ptr<jnivm::Class>& type) {
    if (!type->baseclasses) return nullptr;
    auto bases = type->baseclasses(env);
    return bases.empty() ? nullptr : bases.front();
}

static void registerMemberReflection(jnivm::ENV* env) {
    auto helper = env->GetClass("com/unity3d/player/ReflectionHelper");
    helper->Hook(env, "getMethodID", [](jnivm::ENV* e, std::shared_ptr<jnivm::Class> owner,
                                       std::shared_ptr<jnivm::String> name, std::shared_ptr<jnivm::String> signature,
                                       jboolean is_static) -> std::shared_ptr<jnivm::Method> {
        if (!owner || !name || !signature) { javaError(e, "java/lang/NullPointerException", "null method lookup"); return nullptr; }
        std::fprintf(stderr, "ReflectionHelper method %s.%s %s static=%d\n", owner->nativeprefix.c_str(), name->c_str(), signature->c_str(), is_static);
        std::shared_ptr<jnivm::Method> selected;
        std::shared_ptr<jnivm::Class> declaring;
        float best = 0;
        try {
            auto requested = methodTypes(*signature);
            for (auto current = owner; current && best < 1; current = reflectionSuperclass(e, current)) {
                std::vector<std::shared_ptr<jnivm::Method>> methods;
                { std::lock_guard<std::mutex> lock(current->mtx); methods = current->methods; }
                for (auto& method : methods) {
                    if (method->name != *name || method->_static != !!is_static || method->name == "<init>" ||
                        method->name == "<clinit>" || (!method->nativehandle && !method->native)) continue;
                    float score = reflectionScore(e, methodTypes(method->signature), requested);
                    if (score > best) { best = score; selected = method; declaring = current; }
                    if (score == 1) break;
                }
            }
        } catch (const std::invalid_argument&) {} catch (const std::out_of_range&) {}
        if (!selected) {
            javaError(e, "java/lang/NoSuchMethodError", owner->nativeprefix + "." + *name + *signature);
            return nullptr;
        }
        auto reflected_type = e->GetClass("java/lang/reflect/Method");
        {
            std::lock_guard<std::mutex> lock(reflection_mutex);
            if (selected->clazz.expired()) selected->clazz = reflected_type;
            reflected_declarations.emplace(selected.get(), ReflectedDeclaration{declaring, 1 | (is_static ? 8 : 0)});
        }
        return selected;
    });
    helper->Hook(env, "getFieldID", [](jnivm::ENV* e, std::shared_ptr<jnivm::Class> owner,
                                      std::shared_ptr<jnivm::String> name, std::shared_ptr<jnivm::String> signature,
                                      jboolean is_static) -> std::shared_ptr<jnivm::Field> {
        if (!owner || !name || !signature) { javaError(e, "java/lang/NullPointerException", "null field lookup"); return nullptr; }
        std::fprintf(stderr, "ReflectionHelper field %s.%s %s static=%d\n", owner->nativeprefix.c_str(), name->c_str(), signature->c_str(), is_static);
        std::shared_ptr<jnivm::Field> selected;
        std::shared_ptr<jnivm::Class> declaring;
        float best = 0;
        try {
            auto requested = signature->empty() ? std::vector<std::string>{} : methodTypes("()" + *signature);
            for (auto current = owner; current && best < 1; current = reflectionSuperclass(e, current)) {
                std::vector<std::shared_ptr<jnivm::Field>> fields;
                { std::lock_guard<std::mutex> lock(current->mtx); fields = current->fields; }
                for (auto& field : fields) {
                    if (field->name != *name || field->_static != !!is_static || (!field->getnativehandle && !field->setnativehandle)) continue;
                    float score = reflectionScore(e, {field->type}, requested);
                    if (score > best) { best = score; selected = field; declaring = current; }
                    if (score == 1) break;
                }
            }
        } catch (const std::invalid_argument&) {} catch (const std::out_of_range&) {}
        if (!selected) {
            javaError(e, "java/lang/NoSuchFieldError", owner->nativeprefix + "." + *name + ":" + *signature);
            return nullptr;
        }
        auto reflected_type = e->GetClass("java/lang/reflect/Field");
        {
            std::lock_guard<std::mutex> lock(reflection_mutex);
            if (selected->clazz.expired()) selected->clazz = reflected_type;
            reflected_field_declarations.emplace(selected.get(), ReflectedDeclaration{declaring, 1 | (is_static ? 8 : 0)});
        }
        return selected;
    });
    helper->Hook(env, "getFieldSignature", [](jnivm::ENV* e, std::shared_ptr<jnivm::Field> field) -> std::shared_ptr<jnivm::String> {
        if (!field) { javaError(e, "java/lang/NullPointerException", "null reflected field"); return nullptr; }
        return std::make_shared<jnivm::String>(field->type);
    });
    auto field = env->GetClass("java/lang/reflect/Field");
    field->HookInstanceFunction(env, "getName", [](jnivm::Field* self) { return std::make_shared<jnivm::String>(self->name); });
    field->HookInstanceFunction(env, "getDeclaringClass", [](jnivm::Field* self) { return fieldDeclaration(self).owner; });
    field->HookInstanceFunction(env, "getModifiers", [](jnivm::Field* self) { return fieldDeclaration(self).modifiers; });
    field->HookInstanceFunction(env, "getType", [](jnivm::ENV* e, jnivm::Field* self) {
        size_t offset = 0;
        return e->GetClass(descriptorType(self->type, offset, false).c_str());
    });
}
