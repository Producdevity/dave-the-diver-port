#pragma once
#include "../managed/api.h"

namespace MemoryRuntime {
void install(Managed::Lookup);
void poll(unsigned frame);
bool reclaim_loading();
bool loading();
} // namespace MemoryRuntime
