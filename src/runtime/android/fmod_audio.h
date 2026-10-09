#pragma once
#include "audio_worker.h"

class FmodAudioDevice : public jnivm::Object {
    AudioWorker worker;
    void run(std::atomic<bool>& stopping) {
        JNIEnv* jni = nullptr;
        if (vm->GetJavaVM()->AttachCurrentThread(&jni, nullptr) != JNI_OK || !jni) {
            std::fprintf(stderr, "FMOD audio worker cannot attach to JNI\n");
            return;
        }
        struct Attachment {
            JavaVM* java_vm;
            ~Attachment() { java_vm->DetachCurrentThread(); }
        } attachment{vm->GetJavaVM()};
        pthread_setname_np(pthread_self(), "FMODAudioDevice");
        using GetInfo = jint (*)(JNIEnv*, jobject, jint);
        using Process = jint (*)(JNIEnv*, jobject, jobject);
        const auto info = registeredNative<GetInfo>("org/fmod/FMODAudioDevice", "fmodGetInfo", "(I)I");
        const auto process = registeredNative<Process>("org/fmod/FMODAudioDevice", "fmodProcess", "(Ljava/nio/ByteBuffer;)I");
        auto object = reinterpret_cast<jobject>(this);
        auto& audio = FirmwareAudio::get();
        SDL_AudioDeviceID output = 0;
        jobject buffer = nullptr;
        std::vector<unsigned char> pcm;
        uint32_t queue_limit = 0;
        unsigned retries = 3;
        uint64_t blocks = 0, pcm_nonzero = 0, pcm_samples = 0, empty_queues = 0;
        uint32_t queue_low = UINT32_MAX, queue_high = 0;
        unsigned pcm_peak = 0;
        const bool trace_pcm = std::getenv("DAVE_AUDIO_TRACE") || std::getenv("DAVE_AUDIO_LOAD_TRACE");
        auto release = [&] {
            if (output) { audio.closeOutput(output); output = 0; }
            if (buffer) { jni->DeleteLocalRef(buffer); buffer = nullptr; }
            pcm.clear();
        };
        try {
            if (!audio.playbackReady()) throw std::runtime_error("firmware SDL queued audio unavailable");
            while (!stopping) {
                if (info(jni, object, 3) != 1) {
                    release();
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    continue;
                }
                if (!output) {
                    const auto rate = info(jni, object, 0);
                    const auto frames = info(jni, object, 1);
                    const auto buffers = info(jni, object, 2);
                    const auto channels = info(jni, object, 4);
                    if (rate < 8000 || rate > 192000 || frames < 1 || frames > 16384 ||
                        buffers < 1 || buffers > 64 || (channels != 1 && channels != 2))
                        throw std::runtime_error("unsupported original FMOD PCM configuration");
                    SDL_AudioSpec desired{}, obtained{};
                    desired.freq = rate;
                    desired.format = AUDIO_S16SYS;
                    desired.channels = channels;
                    desired.samples = 1;
                    while (desired.samples < frames) desired.samples *= 2;
                    output = audio.openOutput(nullptr, 0, &desired, &obtained, 0);
                    if (!output) {
                        std::fprintf(stderr, "FMOD SDL open failed: %s\n", audio.error());
                        if (!--retries) break;
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                        continue;
                    }
                    retries = 3;
                    pcm.resize(static_cast<size_t>(frames) * channels * 2);
                    buffer = jni->NewDirectByteBuffer(pcm.data(), pcm.size());
                    if (!buffer || jni->ExceptionCheck()) throw std::runtime_error("FMOD direct PCM buffer unavailable");
                    queue_limit = std::max(static_cast<uint32_t>(pcm.size() * buffers), obtained.size * 2);
                    std::fprintf(stderr, "FMOD SDL PCM rate=%d channels=%d block=%d buffers=%d queue_limit=%u\n", rate, channels, frames, buffers, queue_limit);
                }
                const auto queued = audio.queuedOutput(output);
                if (queued > queue_limit - pcm.size()) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    continue;
                }
                process(jni, object, buffer);
                if (jni->ExceptionCheck()) throw std::runtime_error("FMOD PCM callback raised an exception");
                if (trace_pcm) {
                    if (blocks > 4 && !queued) ++empty_queues;
                    queue_low = std::min(queue_low, queued); queue_high = std::max(queue_high, queued);
                    for(size_t offset=0; offset+2<=pcm.size(); offset+=2) {
                        int16_t sample;std::memcpy(&sample,pcm.data()+offset,2);
                        unsigned magnitude=sample<0?-int(sample):int(sample);
                        pcm_peak=std::max(pcm_peak,magnitude);pcm_nonzero+=sample!=0;pcm_samples++;
                    }
                    if((blocks+1)%512==0) {
                        std::fprintf(stderr,"FMOD PCM samples=%llu nonzero=%llu peak=%u blocks=%llu\n",(unsigned long long)pcm_samples,(unsigned long long)pcm_nonzero,pcm_peak,(unsigned long long)(blocks+1));
                        std::fprintf(stderr,"FMOD queue low=%u high=%u empty=%llu\n",queue_low,queue_high,(unsigned long long)empty_queues);
                        pcm_nonzero=pcm_samples=empty_queues=0;pcm_peak=0;queue_low=UINT32_MAX;queue_high=0;
                    }
                }
                if (audio.queueOutput(output, pcm.data(), pcm.size())) throw std::runtime_error(audio.error());
                audio.pauseOutput(output, 0);
                if (++blocks == 1) std::fprintf(stderr, "FMOD first PCM block queued to firmware SDL\n");
            }
        } catch (const std::exception& exception) {
            std::fprintf(stderr, "FMOD audio worker failed: %s\n", exception.what());
            if (jni->ExceptionCheck()) { jni->ExceptionDescribe(); jni->ExceptionClear(); }
        }
        release();
        std::fprintf(stderr, "FMOD audio worker stopped, blocks=%llu\n", static_cast<unsigned long long>(blocks));
    }
public:
    ~FmodAudioDevice() { stop(); }
    void start() {
        worker.start([this](std::atomic<bool>& stopping) { run(stopping); },
            [](std::exception_ptr error) noexcept {
                try { std::rethrow_exception(error); }
                catch (const std::exception& failure) { std::fprintf(stderr, "FMOD audio worker failed: %s\n", failure.what()); }
                catch (...) { std::fprintf(stderr, "FMOD audio worker failed\n"); }
            });
    }
    void stop() { worker.stop(); }
    bool isRunning() const { return worker.isRunning(); }
};

static std::vector<std::weak_ptr<FmodAudioDevice>> fmod_devices;
static void stopFmodAudio() {
    for (auto& weak : fmod_devices) if (auto device = weak.lock()) device->stop();
    fmod_devices.clear();
}

static void registerFmodAudio(jnivm::ENV* env) {
    auto type = env->GetClass<FmodAudioDevice>("org/fmod/FMODAudioDevice");
    type->Hook(env, "<init>", [](jnivm::ENV* e) {
        auto device = std::make_shared<FmodAudioDevice>();
        device->clazz = e->GetClass("org/fmod/FMODAudioDevice");
        fmod_devices.push_back(device);
        return device;
    });
    type->HookInstanceFunction(env, "start", [](FmodAudioDevice* self) { self->start(); });
    type->HookInstanceFunction(env, "stop", [](FmodAudioDevice* self) { self->stop(); });
    type->HookInstanceFunction(env, "close", [](FmodAudioDevice* self) { self->stop(); });
    type->HookInstanceFunction(env, "isRunning", [](FmodAudioDevice* self) -> jboolean { return self->isRunning(); });
    type->HookInstanceFunction(env, "startAudioRecord", [](jnivm::ENV* e, jint, jint, jint) -> jint {
        javaError(e, "java/lang/SecurityException", "original APK does not request RECORD_AUDIO permission");
        return 0;
    });
    type->HookInstanceFunction(env, "stopAudioRecord", [] {});
}
