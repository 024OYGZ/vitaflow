/* Single translation unit that holds the implementations of the header-only decoders. */
#define MINIMP3_NO_STDIO
#define MINIMP3_NO_SIMD
#define MINIMP3_IMPLEMENTATION
#include "third_party/minimp3_ex.h"

#define DR_FLAC_NO_STDIO
#define DR_FLAC_IMPLEMENTATION
#include "third_party/dr_flac.h"

#define STB_VORBIS_NO_STDIO
#include "third_party/stb_vorbis.c"
