#pragma once

extern "C" void* dave_resources_open(const char*);
extern "C" void dave_resources_close(void*);
extern "C" uint32_t dave_resources_identifier(const void*, const char*, const char*, const char*);

class Resources : public jnivm::Object {
public:
    void* table = nullptr;
    ~Resources() { if (table) dave_resources_close(table); }
};
static std::shared_ptr<Resources> app_resources;

static jint resourceIdentifier(Resources* self, const char* name, const char* type, const char* package) {
    const uint32_t id = dave_resources_identifier(self->table, name, type, package);
    std::fprintf(stderr, "Resources.getIdentifier %s:%s/%s -> 0x%x\n", package, type, name, id);
    return static_cast<jint>(id);
}

static void registerResources(jnivm::ENV* env) {
    auto type = env->GetClass<Resources>("android/content/res/Resources");
    app_resources = std::make_shared<Resources>();
    app_resources->clazz = type;
    app_resources->table = dave_resources_open(application_info->sourceDir->c_str());
    if (!app_resources->table) _exit(91);
    type->HookInstanceFunction(env, "getIdentifier", [](jnivm::ENV* e, Resources* self, std::shared_ptr<jnivm::String> name, std::shared_ptr<jnivm::String> kind, std::shared_ptr<jnivm::String> package) -> jint {
        if (!name) { javaError(e, "java/lang/NullPointerException", "null resource name"); return 0; }
        return resourceIdentifier(self, name->c_str(), kind ? kind->c_str() : "", package ? package->c_str() : "");
    });
    env->GetClass("android/content/Context")->HookInstanceFunction(env, "getResources", [] { return app_resources; });
}
