#pragma once
#include <cstdint>

namespace LivenessHeaders {
enum class Visit { restore, visited, terminal };
enum Property : unsigned { references = 1, filter_match = 2 };

template <class Read, class Properties>
Visit classify(uintptr_t object, Read read, Properties properties) {
    uint64_t header;
    if (!read(object, header))
        return Visit::restore;
    // Unity's liveness walk tags the class pointer after visiting an object.
    if (header & 1)
        return Visit::visited;
    if (properties(uintptr_t(header)) & (references | filter_match))
        return Visit::restore;
    return Visit::terminal;
}
}
