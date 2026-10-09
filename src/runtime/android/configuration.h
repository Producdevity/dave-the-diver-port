#pragma once

class JavaLocale : public jnivm::Object { public: DaveLocale value; };
class JavaLocaleList : public jnivm::Object { public: std::vector<std::shared_ptr<JavaLocale>> values; };
class Configuration : public jnivm::Object {
public:
    jfloat fontScale = 1;
    jint orientation = 0, densityDpi = 0, screenWidthDp = 0, screenHeightDp = 0, smallestScreenWidthDp = 0;
    jint mcc = 0, mnc = 0, screenLayout = 0, uiMode = 0, colorMode = 0;
    jint touchscreen = 0, keyboard = 0, keyboardHidden = 0, hardKeyboardHidden = 0, navigation = 0, navigationHidden = 0;
    std::shared_ptr<JavaLocale> locale;
    std::vector<DaveLocale> locale_values;
};
static std::vector<DaveLocale> (*locale_backend)() = dave_preferred_locales;

static jint screenLayout(jint width, jint height) {
    const int64_t longest = std::max(width, height), shortest = std::min(width, height);
    const jint size = longest < 470 ? 1 : longest >= 960 && shortest >= 720 ? 4 : longest >= 640 && shortest >= 480 ? 3 : 2;
    const jint aspect = longest >= 470 && longest * 3 / 5 >= shortest - 1 ? 0x20 : 0x10;
    const jint compatibility = longest >= 470 && (shortest > 321 || longest > 570) ? 0x10000000 : 0;
    // Android API23 resource thresholds; the SDL drawable is rectangular. Layout direction remains undefined.
    return size | aspect | compatibility | 0x100;
}

static std::shared_ptr<JavaLocale> defaultLocale(jnivm::ENV* env) {
    auto result = std::make_shared<JavaLocale>();
    result->clazz = env->GetClass("java/util/Locale");
    const auto values = locale_backend();
    if (!values.empty()) result->value = values.front();
    return result;
}

static std::shared_ptr<Configuration> resourceConfiguration(jnivm::ENV* env) {
    const auto display = display_backend();
    if (display.id < 0 || display.current.width <= 0 || display.current.height <= 0) {
        javaError(env, "java/lang/IllegalStateException", "configuration requires an attached display");
        return nullptr;
    }
    auto result = std::make_shared<Configuration>();
    result->clazz = env->GetClass("android/content/res/Configuration");
    result->orientation = display.current.width > display.current.height ? 2 : 1;
    result->densityDpi = 160;
    result->screenWidthDp = display.current.width;
    result->screenHeightDp = display.current.height;
    result->smallestScreenWidthDp = std::min(result->screenWidthDp, result->screenHeightDp);
    result->screenLayout = screenLayout(result->screenWidthDp, result->screenHeightDp);
    result->uiMode = 1;
    result->colorMode = 0x05; // WIDE_COLOR_GAMUT_NO | HDR_NO for the SDR sRGB presentation path.
    result->touchscreen = 1;
    result->keyboard = 1;
    result->keyboardHidden = result->hardKeyboardHidden = 2;
    result->navigation = 1;
    result->navigationHidden = 2;
    for (const auto& device : input_backend()) {
        if ((inputSources(device) & source_dpad) == source_dpad) {
            result->navigation = 2;
            result->navigationHidden = 1;
        }
    }
    result->locale = defaultLocale(env);
    result->locale_values = locale_backend();
    return result;
}

static void registerConfiguration(jnivm::ENV* env) {
    auto locale = env->GetClass<JavaLocale>("java/util/Locale");
    locale->Hook(env, "getDefault", &defaultLocale);
    locale->HookInstanceFunction(env, "getLanguage", [](JavaLocale* self) { return std::make_shared<jnivm::String>(self->value.language); });
    locale->HookInstanceFunction(env, "getCountry", [](JavaLocale* self) { return std::make_shared<jnivm::String>(self->value.country); });
    locale->HookInstanceFunction(env, "toString", [](JavaLocale* self) {
        return std::make_shared<jnivm::String>(self->value.language + (self->value.country.empty() ? "" : "_" + self->value.country));
    });
    locale->HookInstanceFunction(env, "toLanguageTag", [](JavaLocale* self) {
        return std::make_shared<jnivm::String>((self->value.language.empty() ? "und" : self->value.language) + (self->value.country.empty() ? "" : "-" + self->value.country));
    });
    auto locale_list = env->GetClass<JavaLocaleList>("android/os/LocaleList");
    locale_list->HookInstanceFunction(env, "size", [](JavaLocaleList* self) -> jint { return self->values.size(); });
    locale_list->HookInstanceFunction(env, "isEmpty", [](JavaLocaleList* self) -> jboolean { return self->values.empty(); });
    locale_list->HookInstanceFunction(env, "get", [](JavaLocaleList* self, jint index) -> std::shared_ptr<JavaLocale> {
        return index >= 0 && static_cast<size_t>(index) < self->values.size() ? self->values[index] : nullptr;
    });
    auto config = env->GetClass<Configuration>("android/content/res/Configuration");
    config->HookInstanceFunction(env, "getLocales", [](jnivm::ENV* e, Configuration* self) {
        auto result = std::make_shared<JavaLocaleList>();
        result->clazz = e->GetClass("android/os/LocaleList");
        if (self->locale) result->values.push_back(self->locale);
        for (const auto& value : self->locale_values) {
            bool duplicate = false;
            for (const auto& previous : result->values)
                duplicate |= previous->value.language == value.language && previous->value.country == value.country;
            if (duplicate) continue;
            auto item = std::make_shared<JavaLocale>();
            item->clazz = e->GetClass("java/util/Locale");
            item->value = value;
            result->values.push_back(std::move(item));
        }
        return result;
    });
    config->Hook(env, "<init>", [] { return std::make_shared<Configuration>(); });
    config->Hook(env, "<init>", [](jnivm::ENV* e, std::shared_ptr<Configuration> source) -> std::shared_ptr<Configuration> {
        if (!source) { javaError(e, "java/lang/NullPointerException", "null configuration"); return nullptr; }
        auto result = std::make_shared<Configuration>(*source);
        if (source->locale) result->locale = std::make_shared<JavaLocale>(*source->locale);
        return result;
    });
#define CONFIG_FIELD(name) config->HookInstanceProperty(env, #name, &Configuration::name);
    CONFIG_FIELD(fontScale) CONFIG_FIELD(orientation) CONFIG_FIELD(densityDpi)
    CONFIG_FIELD(mcc) CONFIG_FIELD(mnc) CONFIG_FIELD(screenLayout) CONFIG_FIELD(uiMode) CONFIG_FIELD(colorMode)
    CONFIG_FIELD(screenWidthDp) CONFIG_FIELD(screenHeightDp) CONFIG_FIELD(smallestScreenWidthDp)
    CONFIG_FIELD(touchscreen) CONFIG_FIELD(keyboard) CONFIG_FIELD(keyboardHidden) CONFIG_FIELD(hardKeyboardHidden)
    CONFIG_FIELD(navigation) CONFIG_FIELD(navigationHidden) CONFIG_FIELD(locale)
#undef CONFIG_FIELD
    auto resources = env->GetClass("android/content/res/Resources");
    resources->HookInstanceFunction(env, "getConfiguration", &resourceConfiguration);
    resources->HookInstanceFunction(env, "getDisplayMetrics", [](jnivm::ENV* e) -> std::shared_ptr<DisplayMetrics> {
        auto config = resourceConfiguration(e);
        if (!config) return nullptr;
        auto result = std::make_shared<DisplayMetrics>();
        result->clazz = e->GetClass("android/util/DisplayMetrics");
        result->widthPixels = config->screenWidthDp;
        result->heightPixels = config->screenHeightDp;
        return result;
    });
}
