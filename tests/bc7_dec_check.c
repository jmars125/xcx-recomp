// runtime/bc7_dec.c on blocks given as hex on stdin, one 16-byte block a line; prints each block's 4 x 4 RGBA texels as
// hex, one line a block (tests/bc7_dec_test.py compares them with its own decoder).
#include "../runtime/bc7_dec.c"
#include <stdio.h>

int main(void) {
    char line[128];
    while (fgets(line, sizeof line, stdin)) {
        uint8_t blk[16], out[64];
        for (int i = 0; i < 16; i++) {
            unsigned v = 0;
            if (sscanf(line + 2 * i, "%2x", &v) != 1) return 2;
            blk[i] = (uint8_t)v;
        }
        bc7_block_rgba(blk, out);
        for (int i = 0; i < 64; i++) printf("%02x", out[i]);
        printf("\n");
    }
    return 0;
}
