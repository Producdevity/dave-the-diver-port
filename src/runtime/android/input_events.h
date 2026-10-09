#pragma once

class InputEvent : public jnivm::Object { public: DaveInputEvent data; };
class KeyEvent : public InputEvent {};
class MotionEvent : public InputEvent {};
class KeyCharacterMap : public jnivm::Object { public: std::shared_ptr<InputDevice> device; };

static std::shared_ptr<InputEvent> inputEvent(jnivm::ENV* env, const DaveInputEvent& data) {
    std::shared_ptr<InputEvent> value;
    if (data.motion) { value = std::make_shared<MotionEvent>(); value->clazz = env->GetClass("android/view/MotionEvent"); }
    else { value = std::make_shared<KeyEvent>(); value->clazz = env->GetClass("android/view/KeyEvent"); }
    value->data = data;
    return value;
}
static void registerInputEvents(jnivm::ENV* env) {
    auto map_type = env->GetClass<KeyCharacterMap>("android/view/KeyCharacterMap");
    env->GetClass("android/view/KeyCharacterMap$UnavailableException")->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/RuntimeException")}; };
    map_type->Hook(env, "load", [](jnivm::ENV* e, jint id) -> std::shared_ptr<KeyCharacterMap> {
        auto device = inputDevice(e, id);
        if (!device) { javaError(e, "android/view/KeyCharacterMap$UnavailableException", "no character map for input device"); return nullptr; }
        auto value = std::make_shared<KeyCharacterMap>();
        value->clazz = e->GetClass("android/view/KeyCharacterMap");
        value->device = device;
        std::fprintf(stderr, "KeyCharacterMap.load gamepad=%d non-printing\n", id);
        return value;
    });
    map_type->HookInstanceFunction(env, "get", [](jint, jint) -> jint { return 0; });
    map_type->HookInstanceFunction(env, "getKeyboardType", []() -> jint { return 5; });
    map_type->HookInstanceFunction(env, "isPrintingKey", [](jint) -> jboolean { return JNI_FALSE; });
    auto base = env->GetClass<InputEvent>("android/view/InputEvent");
    auto key = env->GetClass<KeyEvent>("android/view/KeyEvent");
    auto motion = env->GetClass<MotionEvent>("android/view/MotionEvent");
    for (const auto& type : {key, motion}) type->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("android/view/InputEvent")}; };
    base->HookInstanceFunction(env, "getDevice", [](jnivm::ENV* e, InputEvent* self) { return inputDevice(e, self->data.device); });
    base->HookInstanceFunction(env, "getDeviceId", [](InputEvent* self) -> jint { return self->data.device; });
    base->HookInstanceFunction(env, "getSource", [](InputEvent* self) -> jint { return self->data.source; });
    base->HookInstanceFunction(env, "getEventTime", [](InputEvent* self) -> jlong { return self->data.time; });
    base->HookInstanceFunction(env, "getDownTime", [](InputEvent* self) -> jlong { return self->data.down; });
    base->HookInstanceFunction(env, "getAction", [](InputEvent* self) -> jint { return self->data.action; });
    base->HookInstanceFunction(env, "getFlags", []() -> jint { return 0; });
    base->HookInstanceFunction(env, "getMetaState", []() -> jint { return 0; });
    key->HookInstanceFunction(env, "getKeyCode", [](KeyEvent* self) -> jint { return self->data.code; });
    for (const char* name : {"getModifiers", "getRepeatCount", "getUnicodeChar", "getScanCode"}) key->HookInstanceFunction(env, name, []() -> jint { return 0; });
    key->HookInstanceFunction(env, "getUnicodeChar", [](jint) -> jint { return 0; });
    key->HookInstanceFunction(env, "getCharacters", []() -> std::shared_ptr<jnivm::String> { return nullptr; });
    for (const char* name : {"isAltPressed", "isCtrlPressed", "isShiftPressed"}) key->HookInstanceFunction(env, name, []() -> jboolean { return JNI_FALSE; });
    for (const auto& field : {std::make_pair("KEYCODE_CAMERA", 27), {"KEYCODE_VOLUME_DOWN", 25}, {"KEYCODE_VOLUME_UP", 24}, {"KEYCODE_ZOOM_IN", 168}, {"KEYCODE_ZOOM_OUT", 169}})
        key->HookGetterFunction(env, field.first, [code = field.second]() -> jint { return code; });
    motion->HookInstanceFunction(env, "getActionMasked", [](MotionEvent* self) -> jint { return self->data.action; });
    motion->HookInstanceFunction(env, "getPointerCount", []() -> jint { return 1; });
    for (const char* name : {"getActionButton", "getActionIndex", "getButtonState", "getClassification", "getEdgeFlags", "getHistorySize"})
        motion->HookInstanceFunction(env, name, []() -> jint { return 0; });
    auto validPointer = [](jnivm::ENV* e, jint index) {
        if (index == 0) return true;
        javaError(e, "java/lang/IllegalArgumentException", "joystick pointer index"); return false;
    };
    motion->HookInstanceFunction(env, "getPointerId", [validPointer](jnivm::ENV* e, jint index) -> jint { validPointer(e, index); return 0; });
    motion->HookInstanceFunction(env, "getToolType", [validPointer](jnivm::ENV* e, jint index) -> jint { validPointer(e, index); return 0; });
    motion->HookInstanceFunction(env, "getAxisValue", [validPointer](jnivm::ENV* e, MotionEvent* self, jint axis, jint index) -> jfloat {
        if (!validPointer(e, index) || axis < 0 || axis >= 32) return 0;
        return self->data.axes[axis];
    });
    motion->HookInstanceFunction(env, "getAxisValue", [](MotionEvent* self, jint axis) -> jfloat { return axis >= 0 && axis < 32 ? self->data.axes[axis] : 0; });
    for (auto item : {std::make_pair("getX", 0), {"getY", 1}}) {
        motion->HookInstanceFunction(env, item.first, [axis = item.second](MotionEvent* self) -> jfloat { return self->data.axes[axis]; });
        motion->HookInstanceFunction(env, item.first, [validPointer, axis = item.second](jnivm::ENV* e, MotionEvent* self, jint index) -> jfloat { return validPointer(e, index) ? self->data.axes[axis] : 0; });
    }
    for (const char* name : {"getPressure", "getSize", "getOrientation", "getTouchMajor", "getTouchMinor"}) {
        motion->HookInstanceFunction(env, name, []() -> jfloat { return 0; });
        motion->HookInstanceFunction(env, name, [validPointer](jnivm::ENV* e, jint index) -> jfloat { validPointer(e, index); return 0; });
    }
    for (const char* name : {"getXPrecision", "getYPrecision"}) motion->HookInstanceFunction(env, name, []() -> jfloat { return 1; });
    motion->Hook(env, "obtain", [](jnivm::ENV* e, std::shared_ptr<MotionEvent> event) -> std::shared_ptr<MotionEvent> {
        if (!event) { javaError(e, "java/lang/NullPointerException", "motion event"); return nullptr; }
        return std::static_pointer_cast<MotionEvent>(inputEvent(e, event->data));
    });
    motion->HookInstanceFunction(env, "recycle", [] {});
}
