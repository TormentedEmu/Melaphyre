// The miniaudio implementation with Ogg Vorbis decoding through stb_vorbis, compiled once into the
// `miniaudio` library. The include order is the one miniaudio's documentation prescribes: the
// stb_vorbis header section before the miniaudio implementation (this enables miniaudio's Vorbis
// decoding backend), and the stb_vorbis implementation after it.

#define STB_VORBIS_HEADER_ONLY
#include "extras/stb_vorbis.c" // Enables Vorbis decoding.

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

// The stb_vorbis implementation must come after the implementation of miniaudio.
#undef STB_VORBIS_HEADER_ONLY
#include "extras/stb_vorbis.c"
