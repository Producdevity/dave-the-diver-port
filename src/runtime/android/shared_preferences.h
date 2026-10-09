#pragma once
#include "preferences_store.h"
#include <codecvt>
#include <locale>
#include "preference_collections.h"

class SharedPreferences : public jnivm::Object {
public:
    std::shared_ptr<preferences::Store> store;
};
class PreferenceEditor : public jnivm::Object {
public:
    std::mutex mutex;
    std::shared_ptr<preferences::Store> store;
    preferences::Changes changes;
    bool clear = false;
};
static std::mutex preferences_mutex;
static std::map<std::string, std::shared_ptr<SharedPreferences>> preferences_files;

static std::string preferenceText(jnivm::ENV* env, const std::shared_ptr<jnivm::String>& value) {
    auto bytes = utf8Bytes(env, value.get());
    return {reinterpret_cast<const char*>(bytes->getArray()), static_cast<size_t>(bytes->getSize())};
}
static std::shared_ptr<jnivm::String> preferenceString(jnivm::ENV* env, const std::string& text) {
    std::wstring_convert<std::codecvt_utf8_utf16<char16_t>, char16_t> codec;
    auto utf16 = codec.from_bytes(text);
    auto jni = env->GetJNIEnv();
    auto value = jni->NewString(reinterpret_cast<const jchar*>(utf16.data()), utf16.size());
    auto result = jnivm::JNITypes<std::shared_ptr<jnivm::String>>::JNICast(env, value);
    jni->DeleteLocalRef(value);
    return result;
}

static std::shared_ptr<SharedPreferences> openPreferences(jnivm::ENV* env, jnivm::Object*, std::shared_ptr<jnivm::String> name, jint mode) {
    if (!name) { javaError(env, "java/lang/NullPointerException", "null preferences name"); return nullptr; }
    std::string filename = preferenceText(env, name);
    if (mode != 0 || filename.find('/') != std::string::npos || filename.find('\0') != std::string::npos) {
        javaError(env, "java/lang/IllegalArgumentException", "unsupported preferences name or mode"); return nullptr;
    }
    auto directory = appDirectory(env, "shared_prefs");
    if (!directory) { javaError(env, "java/lang/IllegalStateException", "preferences directory unavailable"); return nullptr; }
    const std::string path = directory->path + "/" + filename + ".xml";
    std::lock_guard<std::mutex> lock(preferences_mutex);
    auto found = preferences_files.find(path);
    if (found != preferences_files.end()) return found->second;
    try {
        auto result = std::make_shared<SharedPreferences>();
        result->clazz = env->GetClass("android/content/SharedPreferences");
        result->store = std::make_shared<preferences::Store>(path);
        preferences_files.emplace(path, result);
        std::fprintf(stderr, "Opened persistent preferences %s\n", path.c_str());
        return result;
    } catch (const std::exception& error) {
        javaError(env, "java/lang/IllegalStateException", error.what()); return nullptr;
    }
}

template<class T> static T readPreference(jnivm::ENV* env, SharedPreferences* self, std::shared_ptr<jnivm::String> key, T fallback) {
    if (!key) { javaError(env, "java/lang/NullPointerException", "null preferences key"); return fallback; }
    auto value = self->store->get(preferenceText(env, key));
    if (!value) return fallback;
    if (auto result = std::get_if<T>(&*value)) return *result;
    javaError(env, "java/lang/ClassCastException", "preferences type mismatch"); return fallback;
}
static std::shared_ptr<PreferenceEditor> changePreference(jnivm::ENV* env, PreferenceEditor* self, std::shared_ptr<jnivm::String> key, std::optional<preferences::Value> value) {
    if (!key) { javaError(env, "java/lang/NullPointerException", "null preferences key"); return nullptr; }
    std::lock_guard<std::mutex> lock(self->mutex);
    self->changes[preferenceText(env, key)] = std::move(value);
    return std::static_pointer_cast<PreferenceEditor>(self->shared_from_this());
}
static jboolean commitPreferences(PreferenceEditor* self) {
    std::lock_guard<std::mutex> lock(self->mutex);
    bool ok = self->store->commit(self->changes, self->clear);
    self->changes.clear();
    self->clear = false;
    if (!ok) std::fprintf(stderr, "Preferences commit failed\n");
    return ok;
}

static void registerPreferences(jnivm::ENV* env) {
    registerPreferenceCollections(env);
    auto prefs = env->GetClass<SharedPreferences>("android/content/SharedPreferences");
    auto editor = env->GetClass<PreferenceEditor>("android/content/SharedPreferences$Editor");
    env->GetClass("android/content/Context")->HookInstanceFunction(env, "getSharedPreferences", &openPreferences);
    prefs->HookInstanceFunction(env, "getAll", [](jnivm::ENV* e, SharedPreferences* self) {
        auto result = std::make_shared<PreferenceMap>();
        result->clazz = e->GetClass("java/util/Map");
        for (const auto& item : self->store->snapshot()) result->entries[item.first] = preferenceObject(e, item.second);
        return result;
    });
    prefs->HookInstanceFunction(env, "getStringSet", [](jnivm::ENV* e, SharedPreferences* self, std::shared_ptr<jnivm::String> key, std::shared_ptr<PreferenceSet> fallback) -> std::shared_ptr<PreferenceSet> {
        if (!key) { javaError(e, "java/lang/NullPointerException", "null preferences key"); return nullptr; }
        auto value = self->store->get(preferenceText(e, key));
        if (!value) return fallback;
        if (!std::holds_alternative<std::set<std::string>>(*value)) { javaError(e, "java/lang/ClassCastException", "preferences type mismatch"); return nullptr; }
        return std::dynamic_pointer_cast<PreferenceSet>(preferenceObject(e, *value));
    });
    prefs->HookInstanceFunction(env, "getBoolean", [](jnivm::ENV* e, SharedPreferences* self, std::shared_ptr<jnivm::String> key, jboolean fallback) -> jboolean { return readPreference<bool>(e, self, key, fallback); });
    prefs->HookInstanceFunction(env, "getInt", [](jnivm::ENV* e, SharedPreferences* self, std::shared_ptr<jnivm::String> key, jint fallback) -> jint { return readPreference<int32_t>(e, self, key, fallback); });
    prefs->HookInstanceFunction(env, "getLong", [](jnivm::ENV* e, SharedPreferences* self, std::shared_ptr<jnivm::String> key, jlong fallback) -> jlong { return readPreference<int64_t>(e, self, key, fallback); });
    prefs->HookInstanceFunction(env, "getFloat", [](jnivm::ENV* e, SharedPreferences* self, std::shared_ptr<jnivm::String> key, jfloat fallback) -> jfloat { return readPreference<float>(e, self, key, fallback); });
    prefs->HookInstanceFunction(env, "getString", [](jnivm::ENV* e, SharedPreferences* self, std::shared_ptr<jnivm::String> key, std::shared_ptr<jnivm::String> fallback) -> std::shared_ptr<jnivm::String> {
        if (!key) { javaError(e, "java/lang/NullPointerException", "null preferences key"); return nullptr; }
        auto value = self->store->get(preferenceText(e, key));
        if (!value) return fallback;
        if (auto result = std::get_if<std::string>(&*value)) return preferenceString(e, *result);
        javaError(e, "java/lang/ClassCastException", "preferences type mismatch"); return nullptr;
    });
    prefs->HookInstanceFunction(env, "contains", [](jnivm::ENV* e, SharedPreferences* self, std::shared_ptr<jnivm::String> key) -> jboolean {
        if (!key) { javaError(e, "java/lang/NullPointerException", "null preferences key"); return JNI_FALSE; }
        return self->store->get(preferenceText(e, key)).has_value();
    });
    prefs->HookInstanceFunction(env, "edit", [](jnivm::ENV* e, SharedPreferences* self) {
        auto result = std::make_shared<PreferenceEditor>();
        result->clazz = e->GetClass("android/content/SharedPreferences$Editor");
        result->store = self->store;
        return result;
    });
    editor->HookInstanceFunction(env, "putBoolean", [](jnivm::ENV* e, PreferenceEditor* self, std::shared_ptr<jnivm::String> key, jboolean value) { return changePreference(e, self, key, bool(value)); });
    editor->HookInstanceFunction(env, "putInt", [](jnivm::ENV* e, PreferenceEditor* self, std::shared_ptr<jnivm::String> key, jint value) { return changePreference(e, self, key, int32_t(value)); });
    editor->HookInstanceFunction(env, "putLong", [](jnivm::ENV* e, PreferenceEditor* self, std::shared_ptr<jnivm::String> key, jlong value) { return changePreference(e, self, key, int64_t(value)); });
    editor->HookInstanceFunction(env, "putFloat", [](jnivm::ENV* e, PreferenceEditor* self, std::shared_ptr<jnivm::String> key, jfloat value) { return changePreference(e, self, key, float(value)); });
    editor->HookInstanceFunction(env, "putString", [](jnivm::ENV* e, PreferenceEditor* self, std::shared_ptr<jnivm::String> key, std::shared_ptr<jnivm::String> value) { return changePreference(e, self, key, value ? std::optional<preferences::Value>(preferenceText(e, value)) : std::nullopt); });
    editor->HookInstanceFunction(env, "putStringSet", [](jnivm::ENV* e, PreferenceEditor* self, std::shared_ptr<jnivm::String> key, std::shared_ptr<PreferenceSet> value) -> std::shared_ptr<PreferenceEditor> {
        if (!value) return changePreference(e, self, key, std::nullopt);
        std::set<std::string> strings;
        for (const auto& item : value->values) {
            auto text = std::dynamic_pointer_cast<jnivm::String>(item);
            if (!text) { javaError(e, "java/lang/ClassCastException", "non-string preference set member"); return nullptr; }
            strings.insert(preferenceText(e, text));
        }
        return changePreference(e, self, key, std::move(strings));
    });
    editor->HookInstanceFunction(env, "remove", [](jnivm::ENV* e, PreferenceEditor* self, std::shared_ptr<jnivm::String> key) { return changePreference(e, self, key, std::nullopt); });
    editor->HookInstanceFunction(env, "clear", [](PreferenceEditor* self) {
        std::lock_guard<std::mutex> lock(self->mutex);
        self->clear = true;
        return std::static_pointer_cast<PreferenceEditor>(self->shared_from_this());
    });
    editor->HookInstanceFunction(env, "commit", &commitPreferences);
    editor->HookInstanceFunction(env, "apply", [](PreferenceEditor* self) { commitPreferences(self); });
}
