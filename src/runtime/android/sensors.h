#pragma once

class Sensor : public jnivm::Object {};
class SensorManager : public jnivm::Object {};
static std::function<int()> sensor_inventory = &dave_sensor_count;

static std::shared_ptr<Sensor> defaultSensor(jnivm::ENV* env, jint) {
    const int count = sensor_inventory();
    if (count < 0) javaError(env, "java/lang/IllegalStateException", "Firmware sensor inventory is unavailable");
    else if (count > 0) javaError(env, "java/lang/UnsupportedOperationException", "Sensor event forwarding is not implemented");
    return nullptr;
}

static void toggleGyroscopeSensor(jnivm::ENV* env, jboolean enabled) {
    const auto sensor = defaultSensor(env, 11);
    if (!sensor) return;
    (void)enabled;
    javaError(env, "java/lang/UnsupportedOperationException", "Sensor event forwarding is not implemented");
}

static void registerSensors(jnivm::ENV* env) {
    auto sensor = env->GetClass<Sensor>("android/hardware/Sensor");
    sensor->HookGetterFunction(env, "TYPE_ACCELEROMETER", []() -> jint { return 1; });
    auto manager_type = env->GetClass<SensorManager>("android/hardware/SensorManager");
    manager_type->HookInstanceFunction(env, "getDefaultSensor", &defaultSensor);
    auto manager = std::make_shared<SensorManager>();
    manager->clazz = manager_type;
    system_services["sensor"] = manager;
    env->GetClass("android/content/Context")->HookGetterFunction(env, "SENSOR_SERVICE", [] { return std::make_shared<jnivm::String>("sensor"); });
    for (auto type : {sensor, manager_type}) type->baseclasses = [](jnivm::ENV* e) {
        return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object")};
    };
}
