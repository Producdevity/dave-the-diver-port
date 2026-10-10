#pragma once
#include <stdint.h>

extern "C" {
__attribute__((visibility("hidden"))) extern uintptr_t dave_fish_spawn_resume;
__attribute__((visibility("hidden"))) extern uintptr_t dave_fish_spawn_default;
__attribute__((visibility("hidden"))) extern uintptr_t dave_fish_spawn_random;
__attribute__((visibility("hidden"))) extern uintptr_t dave_fish_spawn_yield;
__attribute__((visibility("hidden"))) unsigned dave_fish_spawn_ready(void* allocator, void* iterator);
__attribute__((visibility("hidden"))) void dave_fish_spawn_gate();
__attribute__((visibility("hidden"))) bool dave_install_fish_spawn_gate(uintptr_t il2cpp_base);
}
