#pragma once
#include "../managed/api.h"
#include <memory>

namespace Catalogue::Stream {
struct Mapping {
    uintptr_t owner{};
    const unsigned char *data{};
    size_t size{};
    ~Mapping();
};
using ArrayRead = void *(*)(void *, uint32_t, bool, void *);
std::shared_ptr<Mapping> find(void *reader);
void *array(ArrayRead original, void *reader, uint32_t offset, bool cache, void *method_info);
void install(Managed::Lookup lookup, const char *asset_root);
} // namespace Catalogue::Stream
