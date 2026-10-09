#pragma once
class PreferenceMap : public jnivm::Object { public: std::map<std::string, std::shared_ptr<jnivm::Object>> entries; };
class PreferenceSet : public jnivm::Object { public: std::vector<std::shared_ptr<jnivm::Object>> values; };
class PreferenceIterator : public jnivm::Object {
public:
    std::vector<std::shared_ptr<jnivm::Object>> values;
    size_t index = 0;
};
class PreferenceEntry : public jnivm::Object {
public:
    std::shared_ptr<jnivm::String> key;
    std::shared_ptr<jnivm::Object> value;
};
class Long : public jnivm::Object { public: jlong value; };
class Float : public jnivm::Object { public: jfloat value; };
class Boolean : public jnivm::Object { public: jboolean value; };

template<class T, class V> static std::shared_ptr<jnivm::Object> boxed(jnivm::ENV* env, const char* name, V value) {
    auto result = std::make_shared<T>();
    result->clazz = env->GetClass(name);
    result->value = value;
    return result;
}
static std::shared_ptr<jnivm::String> preferenceString(jnivm::ENV*, const std::string&);
static std::string preferenceText(jnivm::ENV*, const std::shared_ptr<jnivm::String>&);
static std::shared_ptr<jnivm::Object> preferenceObject(jnivm::ENV* env, const preferences::Value& value) {
    return std::visit([&](const auto& item) -> std::shared_ptr<jnivm::Object> {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, bool>) return boxed<Boolean>(env, "java/lang/Boolean", item);
        else if constexpr (std::is_same_v<T, int32_t>) return boxed<Integer>(env, "java/lang/Integer", item);
        else if constexpr (std::is_same_v<T, int64_t>) return boxed<Long>(env, "java/lang/Long", item);
        else if constexpr (std::is_same_v<T, float>) return boxed<Float>(env, "java/lang/Float", item);
        else if constexpr (std::is_same_v<T, std::string>) return preferenceString(env, item);
        else {
            auto set = std::make_shared<PreferenceSet>();
            set->clazz = env->GetClass("java/util/Set");
            for (const auto& text : item) set->values.push_back(preferenceString(env, text));
            return set;
        }
    }, value);
}

static void registerPreferenceCollections(jnivm::ENV* env) {
    auto map = env->GetClass<PreferenceMap>("java/util/Map");
    auto set = env->GetClass<PreferenceSet>("java/util/Set");
    auto iterator = env->GetClass<PreferenceIterator>("java/util/Iterator");
    auto entry = env->GetClass<PreferenceEntry>("java/util/Map$Entry");
    env->GetClass<Integer>("java/lang/Integer")->HookInstanceFunction(env, "intValue", [](Integer* self) -> jint { return self->value; });
    env->GetClass<Long>("java/lang/Long")->HookInstanceFunction(env, "longValue", [](Long* self) -> jlong { return self->value; });
    env->GetClass<Float>("java/lang/Float")->HookInstanceFunction(env, "floatValue", [](Float* self) -> jfloat { return self->value; });
    env->GetClass<Boolean>("java/lang/Boolean")->Hook(env, "<init>", [](jnivm::ENV* e, jboolean value) { return std::static_pointer_cast<Boolean>(boxed<Boolean>(e, "java/lang/Boolean", value)); });
    env->GetClass<Boolean>("java/lang/Boolean")->HookInstanceFunction(env, "booleanValue", [](Boolean* self) -> jboolean { return self->value; });
    map->HookInstanceFunction(env, "size", [](PreferenceMap* self) -> jint { return self->entries.size(); });
    map->HookInstanceFunction(env, "isEmpty", [](PreferenceMap* self) -> jboolean { return self->entries.empty(); });
    map->HookInstanceFunction(env, "get", [](jnivm::ENV* e, PreferenceMap* self, std::shared_ptr<jnivm::Object> key) -> std::shared_ptr<jnivm::Object> {
        auto text = std::dynamic_pointer_cast<jnivm::String>(key);
        if (!text) return nullptr;
        auto found = self->entries.find(preferenceText(e, text));
        return found == self->entries.end() ? nullptr : found->second;
    });
    map->HookInstanceFunction(env, "containsKey", [](jnivm::ENV* e, PreferenceMap* self, std::shared_ptr<jnivm::Object> key) -> jboolean {
        auto text = std::dynamic_pointer_cast<jnivm::String>(key);
        return text && self->entries.count(preferenceText(e, text));
    });
    map->HookInstanceFunction(env, "keySet", [](jnivm::ENV* e, PreferenceMap* self) {
        auto result = std::make_shared<PreferenceSet>();
        result->clazz = e->GetClass("java/util/Set");
        for (const auto& item : self->entries) result->values.push_back(preferenceString(e, item.first));
        return result;
    });
    map->HookInstanceFunction(env, "entrySet", [](jnivm::ENV* e, PreferenceMap* self) {
        auto result = std::make_shared<PreferenceSet>();
        result->clazz = e->GetClass("java/util/Set");
        for (const auto& item : self->entries) {
            auto entry = std::make_shared<PreferenceEntry>();
            entry->clazz = e->GetClass("java/util/Map$Entry");
            entry->key = preferenceString(e, item.first);
            entry->value = item.second;
            result->values.push_back(entry);
        }
        return result;
    });
    set->HookInstanceFunction(env, "size", [](PreferenceSet* self) -> jint { return self->values.size(); });
    set->HookInstanceFunction(env, "isEmpty", [](PreferenceSet* self) -> jboolean { return self->values.empty(); });
    set->HookInstanceFunction(env, "iterator", [](jnivm::ENV* e, PreferenceSet* self) {
        auto result = std::make_shared<PreferenceIterator>();
        result->clazz = e->GetClass("java/util/Iterator");
        result->values = self->values;
        return result;
    });
    set->HookInstanceFunction(env, "toArray", [](PreferenceSet* self) {
        auto result = std::make_shared<jnivm::Array<jnivm::Object>>(self->values.size());
        for (size_t i = 0; i < self->values.size(); ++i) (*result)[i] = self->values[i];
        return result;
    });
    iterator->HookInstanceFunction(env, "hasNext", [](PreferenceIterator* self) -> jboolean { return self->index < self->values.size(); });
    iterator->HookInstanceFunction(env, "next", [](jnivm::ENV* e, PreferenceIterator* self) -> std::shared_ptr<jnivm::Object> {
        if (self->index == self->values.size()) { javaError(e, "java/util/NoSuchElementException", "iterator exhausted"); return nullptr; }
        return self->values[self->index++];
    });
    entry->HookInstanceFunction(env, "getKey", [](PreferenceEntry* self) -> std::shared_ptr<jnivm::Object> { return self->key; });
    entry->HookInstanceFunction(env, "getValue", [](PreferenceEntry* self) { return self->value; });
}
