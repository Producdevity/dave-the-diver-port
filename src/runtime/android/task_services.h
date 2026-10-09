#pragma once

class BackgroundTaskManager : public jnivm::Object {
public:
    std::shared_ptr<Activity> context;
};
class TaskServices : public EssentialFeature {
public:
    std::shared_ptr<BackgroundTaskManager> task_manager;
};
static std::shared_ptr<BackgroundTaskManager> newBackgroundTaskManager(jnivm::ENV* env, std::shared_ptr<Activity> context) {
    auto result = std::make_shared<BackgroundTaskManager>();
    result->clazz = env->GetClass("com/voxelbusters/essentialkit/taskservices/BackgroundTaskManager");
    result->context = std::move(context);
    return result;
}
static void registerTaskServices(jnivm::ENV* env) {
    auto manager = env->GetClass<BackgroundTaskManager>("com/voxelbusters/essentialkit/taskservices/BackgroundTaskManager");
    manager->baseclasses = [](jnivm::ENV* e) { return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object")}; };
    manager->Hook(env, "<init>", &newBackgroundTaskManager);
    auto type = env->GetClass<TaskServices>("com/voxelbusters/essentialkit/taskservices/TaskServices");
    type->baseclasses = [](jnivm::ENV* e) {
        return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object"), e->GetClass("com/voxelbusters/essentialkit/utilities/common/interfaces/IFeature")};
    };
    type->Hook(env, "<init>", [](jnivm::ENV* e, std::shared_ptr<Activity> context) {
        auto result = std::make_shared<TaskServices>();
        result->clazz = e->GetClass("com/voxelbusters/essentialkit/taskservices/TaskServices");
        result->task_manager = newBackgroundTaskManager(e, std::move(context));
        return result;
    });
    type->HookInstanceFunction(env, "getFeatureName", [] { return std::make_shared<jnivm::String>("Task Services"); });
}
