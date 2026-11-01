#pragma once
#include "../managed/api.h"

namespace MemoryRuntime {
void install(Managed::Lookup);
void poll(unsigned frame);
void shutdown();
bool reclaim_loading();
bool loading();
unsigned long available_kib();
} // namespace MemoryRuntime
