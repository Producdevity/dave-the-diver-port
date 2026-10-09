#pragma once
#include <SDL.h>

class AudioManager : public jnivm::Object {};
class AudioDeviceInfo : public jnivm::Object {
public:
    jint id = 0;
    bool input = false;
    std::string name;
};

class FirmwareAudio {
    void* library = nullptr;
    decltype(&SDL_InitSubSystem) init = nullptr;
    decltype(&SDL_QuitSubSystem) quit = nullptr;
    decltype(&SDL_GetNumAudioDevices) count = nullptr;
    decltype(&SDL_GetAudioDeviceName) name = nullptr;
    decltype(&SDL_GetDefaultAudioInfo) defaults = nullptr;
    decltype(&SDL_GetCurrentAudioDriver) driver = nullptr;
    std::map<std::pair<bool, std::string>, jint> ids;
    std::mutex mutex;
    bool ready = false;
public:
    decltype(&SDL_OpenAudioDevice) openOutput = nullptr;
    decltype(&SDL_CloseAudioDevice) closeOutput = nullptr;
    decltype(&SDL_PauseAudioDevice) pauseOutput = nullptr;
    decltype(&SDL_QueueAudio) queueOutput = nullptr;
    decltype(&SDL_GetQueuedAudioSize) queuedOutput = nullptr;
    decltype(&SDL_GetError) error = nullptr;
    FirmwareAudio() {
        library = dlopen("libSDL2-2.0.so.0", RTLD_NOW | RTLD_LOCAL);
        if (!library) return;
#define AUDIO_FUNCTION(field, symbol) field = reinterpret_cast<decltype(field)>(dlsym(library, #symbol))
        AUDIO_FUNCTION(init, SDL_InitSubSystem);
        AUDIO_FUNCTION(quit, SDL_QuitSubSystem);
        AUDIO_FUNCTION(count, SDL_GetNumAudioDevices);
        AUDIO_FUNCTION(name, SDL_GetAudioDeviceName);
        AUDIO_FUNCTION(defaults, SDL_GetDefaultAudioInfo);
        AUDIO_FUNCTION(driver, SDL_GetCurrentAudioDriver);
        AUDIO_FUNCTION(openOutput, SDL_OpenAudioDevice);
        AUDIO_FUNCTION(closeOutput, SDL_CloseAudioDevice);
        AUDIO_FUNCTION(pauseOutput, SDL_PauseAudioDevice);
        AUDIO_FUNCTION(queueOutput, SDL_QueueAudio);
        AUDIO_FUNCTION(queuedOutput, SDL_GetQueuedAudioSize);
        AUDIO_FUNCTION(error, SDL_GetError);
#undef AUDIO_FUNCTION
        ready = init && quit && count && name && driver && init(SDL_INIT_AUDIO) == 0;
        std::fprintf(stderr, "Firmware audio metadata ready=%d driver=%s\n", ready, ready ? driver() : "unavailable");
    }
    ~FirmwareAudio() {
        if (ready) quit(SDL_INIT_AUDIO);
        if (library) dlclose(library);
    }
    static FirmwareAudio& get() { static FirmwareAudio audio; return audio; }
    bool playbackReady() const { return ready && openOutput && closeOutput && pauseOutput && queueOutput && queuedOutput && error; }
    std::vector<std::shared_ptr<AudioDeviceInfo>> devices(jnivm::ENV* env, jint flags) {
        std::lock_guard<std::mutex> lock(mutex);
        std::vector<std::shared_ptr<AudioDeviceInfo>> result;
        if (!ready) { javaError(env, "java/lang/IllegalStateException", "firmware audio unavailable"); return result; }
        for (int input = 0; input <= 1; ++input) {
            if (!(flags & (input ? 1 : 2))) continue;
            const int total = count(input);
            if (total < 0) { javaError(env, "java/lang/UnsupportedOperationException", "firmware cannot enumerate audio devices"); return {}; }
            for (int index = 0; index < total; ++index) {
                const char* label = name(index, input);
                if (!label) { javaError(env, "java/lang/IllegalStateException", "audio device disappeared"); return {}; }
                auto key = std::make_pair(static_cast<bool>(input), std::string(label));
                auto inserted = ids.emplace(key, static_cast<jint>(ids.size() + 1));
                auto device = std::make_shared<AudioDeviceInfo>();
                device->clazz = env->GetClass("android/media/AudioDeviceInfo");
                device->id = inserted.first->second;
                device->input = input;
                device->name = label;
                result.push_back(std::move(device));
            }
        }
        std::fprintf(stderr, "AudioManager.getDevices flags=%d count=%zu\n", flags, result.size());
        return result;
    }
    jint streamVolume(jnivm::ENV* env, jint stream) {
        if (stream != 3) {
            javaError(env, "java/lang/IllegalArgumentException", "unsupported audio stream");
            return 0;
        }
        if (ready && std::strcmp(driver(), "dummy") == 0) return 0;
        javaError(env, "java/lang/UnsupportedOperationException", "firmware mixer volume query unavailable");
        return 0;
    }
    int property(const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex);
        SDL_AudioSpec spec{};
        if (!ready || !defaults || defaults(nullptr, &spec, 0)) return 0;
        if (key == "android.media.property.OUTPUT_SAMPLE_RATE") return spec.freq;
        if (key == "android.media.property.OUTPUT_FRAMES_PER_BUFFER") return spec.samples;
        return 0;
    }
};

static void registerAudio(jnivm::ENV* env) {
    auto device = env->GetClass<AudioDeviceInfo>("android/media/AudioDeviceInfo");
    device->HookGetterFunction(env, "TYPE_BLUETOOTH_A2DP", []() -> jint { return 8; });
    auto manager_class = env->GetClass<AudioManager>("android/media/AudioManager");
    auto manager = std::make_shared<AudioManager>();
    manager->clazz = manager_class;
    system_services["audio"] = manager;
    env->GetClass("android/content/Context")->HookGetterFunction(env, "AUDIO_SERVICE", [] { return std::make_shared<jnivm::String>("audio"); });
    for (auto item : {std::make_pair("GET_DEVICES_INPUTS", 1), std::make_pair("GET_DEVICES_OUTPUTS", 2), std::make_pair("GET_DEVICES_ALL", 3), std::make_pair("STREAM_MUSIC", 3)})
        manager_class->HookGetterFunction(env, item.first, [value = item.second]() -> jint { return value; });
    for (auto item : {std::make_pair("PROPERTY_OUTPUT_SAMPLE_RATE", "android.media.property.OUTPUT_SAMPLE_RATE"),
                      std::make_pair("PROPERTY_OUTPUT_FRAMES_PER_BUFFER", "android.media.property.OUTPUT_FRAMES_PER_BUFFER")})
        manager_class->HookGetterFunction(env, item.first, [value = item.second] { return std::make_shared<jnivm::String>(value); });
    manager_class->HookInstanceFunction(env, "getStreamVolume", [](jnivm::ENV* e, jint stream) -> jint {
        return FirmwareAudio::get().streamVolume(e, stream);
    });
    manager_class->HookInstanceFunction(env, "getDevices", [](jnivm::ENV* e, jint flags) {
        auto devices = FirmwareAudio::get().devices(e, flags);
        auto result = std::make_shared<jnivm::Array<AudioDeviceInfo>>(devices.size());
        for (size_t i = 0; i < devices.size(); ++i) (*result)[i] = std::move(devices[i]);
        return result;
    });
    manager_class->HookInstanceFunction(env, "getProperty", [](std::shared_ptr<jnivm::String> key) -> std::shared_ptr<jnivm::String> {
        const int value = key ? FirmwareAudio::get().property(*key) : 0;
        std::fprintf(stderr, "AudioManager.getProperty %s=%d (zero means unavailable)\n", key ? key->c_str() : "<null>", value);
        return value > 0 ? std::make_shared<jnivm::String>(std::to_string(value)) : nullptr;
    });
    device->HookInstanceFunction(env, "getId", [](AudioDeviceInfo* self) -> jint { return self->id; });
    // SDL reports endpoints, not Android speaker/headset/transport classifications.
    device->HookInstanceFunction(env, "getType", []() -> jint { return 0; });
    device->HookInstanceFunction(env, "isSource", [](AudioDeviceInfo* self) -> jboolean { return self->input; });
    device->HookInstanceFunction(env, "isSink", [](AudioDeviceInfo* self) -> jboolean { return !self->input; });
}
