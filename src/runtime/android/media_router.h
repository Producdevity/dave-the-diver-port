#pragma once

class MediaRoute : public jnivm::Object {};
class MediaRouter : public jnivm::Object {
public:
    std::shared_ptr<MediaRoute> local;
};

static void registerMediaRouter(jnivm::ENV* env) {
    auto route_class = env->GetClass<MediaRoute>("android/media/MediaRouter$RouteInfo");
    route_class->HookInstanceFunction(env, "getPresentationDisplay", [](jnivm::ENV* e) -> std::shared_ptr<Display> {
        const auto info = display_backend();
        if (std::getenv("DAVE_ADAPTER_TRACE"))
            std::fprintf(stderr, "Media route presentation query: firmware displays=%d\n", info.connected_displays);
        if (info.connected_displays > 1)
            javaError(e, "java/lang/UnsupportedOperationException", "external presentation display mapping is not implemented");
        return nullptr;
    });
    auto router_class = env->GetClass<MediaRouter>("android/media/MediaRouter");
    router_class->HookGetterFunction(env, "ROUTE_TYPE_LIVE_VIDEO", []() -> jint { return 2; });
    router_class->HookInstanceFunction(env, "getSelectedRoute", [](MediaRouter* self, jint types) {
        if (std::getenv("DAVE_ADAPTER_TRACE"))
            std::fprintf(stderr, "MediaRouter selected local firmware route types=%x\n", types);
        return self->local;
    });
    router_class->HookInstanceFunction(env, "getDefaultRoute", [](MediaRouter* self) { return self->local; });
    auto router = std::make_shared<MediaRouter>();
    router->clazz = router_class;
    router->local = std::make_shared<MediaRoute>();
    router->local->clazz = route_class;
    system_services["media_router"] = router;
    env->GetClass("android/content/Context")->HookGetterFunction(env, "MEDIA_ROUTER_SERVICE", [] {
        return std::make_shared<jnivm::String>("media_router");
    });
}
