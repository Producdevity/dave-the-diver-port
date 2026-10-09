#pragma once

class AppUpdater : public EssentialFeature {
public:
    std::shared_ptr<Activity> context;
};

static void registerAppUpdater(jnivm::ENV* env) {
    auto type = env->GetClass<AppUpdater>("com/voxelbusters/essentialkit/appupdater/AppUpdater");
    type->baseclasses = [](jnivm::ENV* e) {
        return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/Object"), e->GetClass("com/voxelbusters/essentialkit/utilities/common/interfaces/IFeature")};
    };
    type->Hook(env, "<init>", [](jnivm::ENV* e, std::shared_ptr<Activity> activity) {
        auto result = std::make_shared<AppUpdater>();
        result->clazz = e->GetClass("com/voxelbusters/essentialkit/appupdater/AppUpdater");
        result->context = std::move(activity);
        return result;
    });
    type->HookInstanceFunction(env, "getFeatureName", [] { return std::make_shared<jnivm::String>("In App Update"); });
}
