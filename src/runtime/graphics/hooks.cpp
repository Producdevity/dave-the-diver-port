#include "runtime.h"
#include "../managed/arm64_hook.h"
#include "../managed/scene_window.h"
#include "texture_formats.h"
extern "C" void dave_graphics_native_install(uintptr_t base) {
    TextureFormats::install(base);
}
extern "C" void* dave_graphics_hook_checked(uintptr_t address, const uint32_t* expected, void* target) {
    auto original = Arm64Hook::install(address, expected, target);
    if (!original)
        Managed::fail("unsupported camera code or trampoline");
    return original;
}
extern "C" int dave_graphics_gameplay_scene() {
    auto owner = SceneWindow::scene_loader();
    if (!owner)
        return 0;
    const auto name =
        SceneResidency::text(Managed::call(Managed::method(Managed::klass(owner), "get_CurrentSceneName", 0), owner));
    return name.find("Lobby") != std::string::npos || name.find("Sushi") != std::string::npos ||
           name.find("InGame") != std::string::npos ||
           (name.size() > 3 && name[0] == 'A' && name[1] >= '0' && name[1] <= '9' && name[2] >= '0' && name[2] <= '9');
}
