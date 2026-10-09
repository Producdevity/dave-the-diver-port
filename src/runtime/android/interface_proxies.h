#pragma once

static std::map<std::string, std::function<std::shared_ptr<InterfaceProxy>(jnivm::ENV*)>> interface_proxy_factories;

template<class Listener, class Proxy>
static void registerInterfaceProxy(jnivm::ENV* env, const std::string& interface, const std::string& proxy) {
    env->GetClass<Listener>(interface.c_str());
    env->GetClass<Proxy>(proxy.c_str())->baseclasses = [interface](jnivm::ENV* e) {
        return std::vector<std::shared_ptr<jnivm::Class>>{e->GetClass("java/lang/reflect/Proxy"), e->GetClass(interface.c_str())};
    };
    interface_proxy_factories[interface] = [proxy](jnivm::ENV* e) -> std::shared_ptr<InterfaceProxy> {
        auto result = std::make_shared<Proxy>();
        result->clazz = e->GetClass(proxy.c_str());
        return result;
    };
}
