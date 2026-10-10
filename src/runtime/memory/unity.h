#pragma once
#include <cstdint>

namespace UnityMemory {
void install(uintptr_t base);
void compact_index();
} // namespace UnityMemory
