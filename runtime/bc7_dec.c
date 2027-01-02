// BC7 block decoding on the CPU, for a game picture the overlay derives a texture from (ui/game_font.cpp, the hair of the player's portrait). Our own code,
// written from the BC7 format description (modes 0-7, partitions, anchors, p-bits, rotation and index selection); the GPU samples every
// other picture as BC7.
#include "bc7_dec.h"
#include <string.h>

static const uint16_t P2[64] = {
    0xCCCC, 0x8888, 0xEEEE, 0xECC8, 0xC880, 0xFEEC, 0xFEC8, 0xEC80, 0xC800, 0xFFEC, 0xFE80, 0xE800, 0xFFE8, 0xFF00,
    0xFFF0, 0xF000, 0xF710, 0x008E, 0x7100, 0x08CE, 0x008C, 0x7310, 0x3100, 0x8CCE, 0x088C, 0x3110, 0x6666, 0x366C,
    0x17E8, 0x0FF0, 0x718E, 0x399C, 0xAAAA, 0xF0F0, 0x5A5A, 0x33CC, 0x3C3C, 0x55AA, 0x9696, 0xA55A, 0x73CE, 0x13C8,
    0x324C, 0x3BDC, 0x6996, 0xC33C, 0x9966, 0x0660, 0x0272, 0x04E4, 0x4E40, 0x2720, 0xC936, 0x936C, 0x39C6, 0x639C,
    0x9336, 0x9CC6, 0x817E, 0xE718, 0xCCF0, 0x0FCC, 0x7744, 0xEE22};
static const uint32_t P3[64] = {
    0xAA685050, 0x6A5A5040, 0x5A5A4200, 0x5450A0A8, 0xA5A50000, 0xA0A05050, 0x5555A0A0, 0x5A5A5050, 0xAA550000,
    0xAA555500, 0xAAAA5500, 0x90909090, 0x94949494, 0xA4A4A4A4, 0xA9A59450, 0x2A0A4250, 0xA5945040, 0x0A425054,
    0xA5A5A500, 0x55A0A0A0, 0xA8A85454, 0x6A6A4040, 0xA4A45000, 0x1A1A0500, 0x0050A4A4, 0xAAA59090, 0x14696914,
    0x69691400, 0xA08585A0, 0xAA821414, 0x50A4A450, 0x6A5A0200, 0xA9A58000, 0x5090A0A8, 0xA8A09050, 0x24242424,
    0x00AA5500, 0x24924924, 0x24499224, 0x50A50A50, 0x500AA550, 0xAAAA4444, 0x66660000, 0xA5A0A5A0, 0x50A050A0,
    0x69286928, 0x44AAAA44, 0x66666600, 0xAA444444, 0x54A854A8, 0x95809580, 0x96969600, 0xA85454A8, 0x80959580,
    0xAA141414, 0x96960000, 0xAAAA1414, 0xA05050A0, 0xA0A5A5A0, 0x96000000, 0x40804080, 0xA9A8A9A8, 0xAAAAAA44,
    0x2A4A5254};
static const uint8_t A2[64] = {15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 2,  8, 2, 2, 8,
                               8,  15, 2,  8,  2,  2,  8,  8,  2,  2,  15, 15, 6,  8,  2,  8,  15, 15, 2, 8, 2, 2,
                               2,  15, 15, 6,  6,  2,  6,  8,  15, 15, 2,  2,  15, 15, 15, 15, 15, 2,  2, 15};
static const uint8_t A3a[64] = {3, 3, 15, 15, 8, 3,  15, 15, 8,  8, 6,  6,  6,  5,  3,  3,  3, 3,  8,  15, 3,  3,
                                6, 10, 5,  8,  8, 6,  8,  5,  15, 15, 8, 15, 3, 5,  6,  10, 8, 15, 15, 3,  15, 5,
                                15, 15, 15, 15, 3, 15, 5, 5, 5,  8,  5, 10, 5,  10, 8,  13, 15, 12, 3,  3};
static const uint8_t A3b[64] = {15, 8,  8,  3,  15, 15, 3,  8,  15, 15, 15, 15, 15, 15, 15, 8,  15, 8,  15, 3,  15, 8,
                                15, 8,  3,  15, 6,  10, 15, 15, 10, 8,  15, 3,  15, 10, 10, 8,  9,  10, 6,  15, 8,  15,
                                3,  6,  6,  8,  15, 3,  15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3,  15, 15, 8};
static const uint8_t W2[4] = {0, 21, 43, 64}, W3[8] = {0, 9, 18, 27, 37, 46, 55, 64},
                     W4[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
// per mode: subsets, partition bits, rotation bits, index-select bits, color bits, alpha bits, endpoint p-bits,
// shared p-bits, index bits, second index bits
static const uint8_t MODES[8][10] = {{3, 4, 0, 0, 4, 0, 1, 0, 3, 0}, {2, 6, 0, 0, 6, 0, 0, 1, 3, 0},
                                     {3, 6, 0, 0, 5, 0, 0, 0, 2, 0}, {2, 6, 0, 0, 7, 0, 1, 0, 2, 0},
                                     {1, 0, 2, 1, 5, 6, 0, 0, 2, 3}, {1, 0, 2, 0, 7, 8, 0, 0, 2, 2},
                                     {1, 0, 0, 0, 7, 7, 1, 0, 4, 0}, {2, 6, 0, 0, 5, 5, 1, 0, 2, 0}};

typedef struct {
    const uint8_t *b;
    int pos;
} Bits;
static unsigned take(Bits *s, int n) {
    unsigned r = 0;
    for (int i = 0; i < n; i++, s->pos++) r |= (unsigned)((s->b[s->pos >> 3] >> (s->pos & 7)) & 1) << i;
    return r;
}
static int ext(int v, int bits) { return bits >= 8 ? v : (v << (8 - bits)) | (v >> (2 * bits - 8)); }
static const uint8_t *wtab(int bits) { return bits == 2 ? W2 : bits == 3 ? W3 : W4; }

void bc7_block_rgba(const uint8_t blk[16], uint8_t out[64]) {
    Bits s = {blk, 0};
    int mode = 0;
    while (mode < 8 && !take(&s, 1)) mode++;
    if (mode == 8) {
        memset(out, 0, 64);
        return;
    }
    const uint8_t *M = MODES[mode];
    const int ns = M[0], ab = M[5], ib = M[8], ib2 = M[9];
    const int part = (int)take(&s, M[1]), rot = (int)take(&s, M[2]), sel = (int)take(&s, M[3]), ne = ns * 2;
    int ep[6][4];
    for (int e = 0; e < ne; e++) ep[e][3] = 255;
    for (int c = 0; c < 3; c++)
        for (int e = 0; e < ne; e++) ep[e][c] = (int)take(&s, M[4]);
    if (ab)
        for (int e = 0; e < ne; e++) ep[e][3] = (int)take(&s, ab);
    int cbits = M[4], abits = ab;
    if (M[6]) {
        for (int e = 0; e < ne; e++) {
            int p = (int)take(&s, 1);
            for (int c = 0; c < (ab ? 4 : 3); c++) ep[e][c] = ep[e][c] << 1 | p;
        }
        cbits++, abits += ab ? 1 : 0;
    } else if (M[7]) {
        for (int k = 0; k < ns; k++) {
            int p = (int)take(&s, 1);
            for (int e = 2 * k; e <= 2 * k + 1; e++)
                for (int c = 0; c < 3; c++) ep[e][c] = ep[e][c] << 1 | p;
        }
        cbits++;
    }
    for (int e = 0; e < ne; e++) {
        for (int c = 0; c < 3; c++) ep[e][c] = ext(ep[e][c], cbits);
        ep[e][3] = ab ? ext(ep[e][3], abits) : 255;
    }
    int subset[16], anchor[16] = {0};
    anchor[0] = 1;
    for (int i = 0; i < 16; i++)
        subset[i] = ns == 1 ? 0 : ns == 2 ? (P2[part] >> i) & 1 : (int)((P3[part] >> (2 * i)) & 3);
    if (ns == 2) anchor[A2[part]] = 1;
    if (ns == 3) anchor[A3a[part]] = anchor[A3b[part]] = 1;
    int idx[16], idx2[16];
    for (int i = 0; i < 16; i++) idx[i] = (int)take(&s, anchor[i] ? ib - 1 : ib);
    if (ib2)
        for (int i = 0; i < 16; i++) idx2[i] = (int)take(&s, i == 0 ? ib2 - 1 : ib2);
    const uint8_t *w1 = wtab(ib), *w2 = ib2 ? wtab(ib2) : 0;
    for (int i = 0; i < 16; i++) {
        const int *e0 = ep[2 * subset[i]], *e1 = ep[2 * subset[i] + 1];
        int w, wa;
        if (!ib2) w = wa = w1[idx[i]];
        else if (!sel) w = w1[idx[i]], wa = w2[idx2[i]];
        else w = w2[idx2[i]], wa = w1[idx[i]];
        int px[4];
        for (int c = 0; c < 3; c++) px[c] = ((64 - w) * e0[c] + w * e1[c] + 32) >> 6;
        px[3] = ((64 - wa) * e0[3] + wa * e1[3] + 32) >> 6;
        if (rot) {
            int t = px[rot - 1];
            px[rot - 1] = px[3], px[3] = t;
        }
        for (int c = 0; c < 4; c++) out[4 * i + c] = (uint8_t)px[c];
    }
}
