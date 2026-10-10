#include "../src/runtime/managed/scene_window.h"

bool scene_state_shared(uintptr_t cache, unsigned generation, uintptr_t pending) {
    return SceneResidency::initial_cache == cache && SceneResidency::cache_generation == generation &&
           SceneWindow::pending == pending;
}
