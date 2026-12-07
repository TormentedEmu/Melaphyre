// The xxHash implementation, compiled once into the `xxhash` library (XXH3 and XXH64 for content
// hashes and checksums of the asset pipeline).

#define XXH_STATIC_LINKING_ONLY
#define XXH_IMPLEMENTATION
#include "xxhash.h"
