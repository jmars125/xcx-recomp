// A small QR code generator for a link the game shows on screen (the update window's Release page in Steam's game mode).
// One kind of code only: bytes, error correction level M (about 15 % of the code may be unreadable), versions 1 to 6
// (the longest release address needs version 5).
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    QR_SIDE_MAX = 41,     // version 6: 41 x 41 modules
    QR_TEXT_MAX = 106,    // the most bytes version 6 holds at level M
    QR_QUIET = 4,         // the white border, in modules, a reader needs on every side (the caller draws it)
};

typedef struct {
    int side;                                   // modules on each side
    uint8_t dark[QR_SIDE_MAX][QR_SIDE_MAX];     // [y][x]: 1 is a black module
} QrCode;

// The smallest code that holds text. Returns its side, or 0 when the text is longer than QR_TEXT_MAX bytes.
int qr_encode(QrCode *q, const char *text);

#ifdef __cplusplus
}
#endif
