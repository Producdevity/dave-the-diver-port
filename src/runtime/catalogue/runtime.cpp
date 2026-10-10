#include "runtime.h"
#include "stream.h"

namespace Catalogue::Index {
void install(Managed::Lookup);
}

void CatalogueRuntime::install(Managed::Lookup lookup, const char *asset_root) {
    Catalogue::Stream::install(lookup, asset_root);
    Catalogue::Index::install(lookup);
}
