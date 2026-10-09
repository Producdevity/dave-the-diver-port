#pragma once

static constexpr jint source_gamepad = 0x401, source_dpad = 0x201, source_joystick = 0x1000010;
class InputManager : public jnivm::Object {};
class InputDevice : public jnivm::Object { public: DaveInputDevice info; };
class MotionRange : public jnivm::Object { public: DaveInputAxis axis; };
class InputRangeList : public jnivm::Object { public: std::vector<std::shared_ptr<jnivm::Object>> values; };
static std::vector<DaveInputDevice> (*input_backend)() = dave_input_devices;
struct InputSubscription {
    std::shared_ptr<InputDeviceListener> listener;
    std::shared_ptr<JavaHandler> handler;
    std::vector<DaveInputDevice> previous;
    std::atomic<bool> active{true};
};
static std::mutex input_subscriptions_mutex;
static std::vector<std::shared_ptr<InputSubscription>> input_subscriptions;

static jint inputSources(const DaveInputDevice& info) {
    jint result = source_gamepad;
    if (!info.axes.empty()) result |= source_joystick;
    for (const auto& axis : info.axes) if (axis.axis == 15 || axis.axis == 16) result |= source_dpad;
    return result;
}
static std::shared_ptr<InputDevice> inputDevice(jnivm::ENV* env, jint id) {
    for (const auto& info : input_backend()) if (info.id == id) {
        auto result = std::make_shared<InputDevice>();
        result->clazz = env->GetClass("android/view/InputDevice");
        result->info = info;
        return result;
    }
    return nullptr;
}
static std::shared_ptr<jnivm::Array<jint>> inputDeviceIds() {
    const auto devices = input_backend();
    auto result = std::make_shared<jnivm::Array<jint>>(devices.size());
    for (size_t i = 0; i < devices.size(); ++i) (*result)[i] = devices[i].id;
    return result;
}
static std::shared_ptr<MotionRange> motionRange(jnivm::ENV* env, const DaveInputAxis& axis) {
    auto result = std::make_shared<MotionRange>();
    result->clazz = env->GetClass("android/view/InputDevice$MotionRange");
    result->axis = axis;
    return result;
}
static void inputDeviceChanged(jnivm::ENV* env, InputDeviceListener* self, const char* name, jint id) {
    auto value = std::make_shared<Integer>();
    value->clazz = env->GetClass("java/lang/Integer");
    value->value = id;
    auto args = std::make_shared<jnivm::Array<jnivm::Object>>(1);
    (*args)[0] = value;
    invokeProxy(env, dynamic_cast<InterfaceProxy*>(self), "android/hardware/input/InputManager$InputDeviceListener", name, "(I)V", args);
}
static void updateInputListeners() {
    const auto current = input_backend();
    auto env = vm->GetEnv();
    std::lock_guard<std::mutex> lock(input_subscriptions_mutex);
    for (const auto& subscription : input_subscriptions) {
        auto post = [&](const char* name, jint id) {
            auto callback = std::make_shared<CallbackRunnable>();
            callback->clazz = env->GetClass("com/portmaster/runtime/CallbackRunnable");
            callback->callback = [subscription, name, id] {
                if (subscription->active) inputDeviceChanged(vm->GetEnv().get(), subscription->listener.get(), name, id);
            };
            postDelayed(env.get(), subscription->handler.get(), callback, 0);
        };
        for (const auto& old : subscription->previous) {
            auto found = std::find_if(current.begin(), current.end(), [&](const auto& item) { return item.id == old.id; });
            if (found == current.end()) post("onInputDeviceRemoved", old.id);
            else if (found->generation != old.generation) post("onInputDeviceChanged", old.id);
        }
        for (const auto& added : current)
            if (std::none_of(subscription->previous.begin(), subscription->previous.end(), [&](const auto& item) { return item.id == added.id; }))
                post("onInputDeviceAdded", added.id);
        subscription->previous = current;
    }
}
static void registerInput(jnivm::ENV* env) {
    auto device = env->GetClass<InputDevice>("android/view/InputDevice");
    auto range = env->GetClass<MotionRange>("android/view/InputDevice$MotionRange");
    auto list = env->GetClass<InputRangeList>("java/util/List");
    list->HookInstanceFunction(env, "size", [](InputRangeList* self) -> jint { return self->values.size(); });
    list->HookInstanceFunction(env, "get", [](jnivm::ENV* e, InputRangeList* self, jint index) -> std::shared_ptr<jnivm::Object> {
        if (index < 0 || static_cast<size_t>(index) >= self->values.size()) {
            javaError(e, "java/lang/IndexOutOfBoundsException", "input range list index"); return nullptr;
        }
        return self->values[index];
    });
    list->HookInstanceFunction(env, "toArray", [](InputRangeList* self) {
        auto result = std::make_shared<jnivm::Array<jnivm::Object>>(self->values.size());
        for (size_t i = 0; i < self->values.size(); ++i) (*result)[i] = self->values[i];
        return result;
    });
    list->HookInstanceFunction(env, "iterator", [](jnivm::ENV* e, InputRangeList* self) {
        auto result = std::make_shared<PreferenceIterator>();
        result->clazz = e->GetClass("java/util/Iterator");
        result->values = self->values;
        return result;
    });
    auto listener = env->GetClass<InputDeviceListener>("android/hardware/input/InputManager$InputDeviceListener");
    for (const char* name : {"onInputDeviceAdded", "onInputDeviceRemoved", "onInputDeviceChanged"})
        listener->HookInstanceFunction(env, name, [name](jnivm::ENV* e, InputDeviceListener* self, jint id) { inputDeviceChanged(e, self, name, id); });
    auto manager_class = env->GetClass<InputManager>("android/hardware/input/InputManager");
    auto manager = std::make_shared<InputManager>();
    manager->clazz = manager_class;
    system_services["input"] = manager;
    env->GetClass("android/content/Context")->HookGetterFunction(env, "INPUT_SERVICE", [] { return std::make_shared<jnivm::String>("input"); });
    manager_class->HookInstanceFunction(env, "getInputDeviceIds", &inputDeviceIds);
    manager_class->HookInstanceFunction(env, "getInputDevice", &inputDevice);
    device->Hook(env, "getDeviceIds", &inputDeviceIds);
    device->Hook(env, "getDevice", &inputDevice);
    device->HookInstanceFunction(env, "getId", [](InputDevice* self) -> jint { return self->info.id; });
    device->HookInstanceFunction(env, "getName", [](InputDevice* self) { return std::make_shared<jnivm::String>(self->info.name); });
    device->HookInstanceFunction(env, "getDescriptor", [](InputDevice* self) { return std::make_shared<jnivm::String>(self->info.descriptor); });
    device->HookInstanceFunction(env, "getVendorId", [](InputDevice* self) -> jint { return self->info.vendor; });
    device->HookInstanceFunction(env, "getProductId", [](InputDevice* self) -> jint { return self->info.product; });
    device->HookInstanceFunction(env, "getControllerNumber", [](InputDevice* self) -> jint { return self->info.number; });
    device->HookInstanceFunction(env, "getKeyboardType", []() -> jint { return 0; });
    device->HookInstanceFunction(env, "isVirtual", [](InputDevice* self) -> jboolean { return self->info.virtual_device; });
    device->HookInstanceFunction(env, "getSources", [](InputDevice* self) -> jint { return inputSources(self->info); });
    device->HookInstanceFunction(env, "supportsSource", [](InputDevice* self, jint source) -> jboolean { return (inputSources(self->info) & source) == source; });
    device->HookInstanceFunction(env, "getMotionRanges", [](jnivm::ENV* e, InputDevice* self) {
        auto result = std::make_shared<InputRangeList>();
        result->clazz = e->GetClass("java/util/List");
        for (const auto& axis : self->info.axes) result->values.push_back(motionRange(e, axis));
        return result;
    });
    device->HookInstanceFunction(env, "getMotionRange", [](jnivm::ENV* e, InputDevice* self, jint id) -> std::shared_ptr<MotionRange> {
        for (const auto& axis : self->info.axes) if (axis.axis == id) return motionRange(e, axis);
        return nullptr;
    });
    device->HookInstanceFunction(env, "getMotionRange", [](jnivm::ENV* e, InputDevice* self, jint id, jint source) -> std::shared_ptr<MotionRange> {
        if (source == source_joystick) for (const auto& axis : self->info.axes) if (axis.axis == id) return motionRange(e, axis);
        return nullptr;
    });
    range->HookInstanceFunction(env, "getAxis", [](MotionRange* self) -> jint { return self->axis.axis; });
    range->HookInstanceFunction(env, "getSource", []() -> jint { return source_joystick; });
    range->HookInstanceFunction(env, "getMin", [](MotionRange* self) -> jfloat { return self->axis.minimum; });
    range->HookInstanceFunction(env, "getMax", [](MotionRange* self) -> jfloat { return self->axis.maximum; });
    range->HookInstanceFunction(env, "getRange", [](MotionRange* self) -> jfloat { return self->axis.maximum - self->axis.minimum; });
    for (const char* name : {"getFlat", "getFuzz", "getResolution"}) range->HookInstanceFunction(env, name, []() -> jfloat { return 0; });
    manager_class->HookInstanceFunction(env, "registerInputDeviceListener", [](jnivm::ENV* e, std::shared_ptr<InputDeviceListener> listener, std::shared_ptr<JavaHandler> handler) {
        if (!listener) { javaError(e, "java/lang/IllegalArgumentException", "null input listener"); return; }
        std::lock_guard<std::mutex> lock(input_subscriptions_mutex);
        for (const auto& item : input_subscriptions) if (item->listener == listener) return;
        if (!handler) handler = newHandler(e, thread_looper);
        if (!handler) return;
        auto subscription = std::make_shared<InputSubscription>();
        subscription->listener = std::move(listener);
        subscription->handler = std::move(handler);
        subscription->previous = input_backend();
        input_subscriptions.push_back(std::move(subscription));
    });
    manager_class->HookInstanceFunction(env, "unregisterInputDeviceListener", [](jnivm::ENV* e, std::shared_ptr<InputDeviceListener> listener) {
        if (!listener) { javaError(e, "java/lang/IllegalArgumentException", "null input listener"); return; }
        std::lock_guard<std::mutex> lock(input_subscriptions_mutex);
        for (auto it = input_subscriptions.begin(); it != input_subscriptions.end();) {
            if ((*it)->listener == listener) { (*it)->active = false; it = input_subscriptions.erase(it); }
            else ++it;
        }
    });
}
