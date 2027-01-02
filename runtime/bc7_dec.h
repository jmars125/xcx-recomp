// BC7 block decoding on the CPU (bc7_dec.c).
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// One 16-byte block to its 4 x 4 texels, RGBA8, row by row.
void bc7_block_rgba(const uint8_t blk[16], uint8_t out[64]);

#ifdef __cplusplus
}
#endif
