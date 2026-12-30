// QR code generator (qr_code.h), written from the standard's rules (ISO/IEC 18004): the text as bytes, Reed-Solomon error
// correction in interleaved blocks, the fixed patterns, then the mask with the lowest penalty.
#include "qr_code.h"

#include <stdlib.h>
#include <string.h>

// Level M, by version: data bytes, blocks, error correction bytes per block. The blocks share the data evenly.
static const struct { uint8_t data, blocks, ec; } kVersion[7] = {
    {0, 0, 0}, {16, 1, 10}, {28, 1, 16}, {44, 1, 26}, {64, 2, 18}, {86, 2, 24}, {108, 4, 16},
};

typedef struct {
    QrCode *q;
    uint8_t fixed[QR_SIDE_MAX][QR_SIDE_MAX];   // modules that hold no data: patterns and format bits
} Work;

static void put(Work *w, int x, int y, int dark) {
    w->q->dark[y][x] = dark != 0;
    w->fixed[y][x] = 1;
}

// Multiplication in GF(256) with the QR polynomial x^8 + x^4 + x^3 + x^2 + 1.
static uint8_t gf_mul(uint8_t a, uint8_t b) {
    unsigned r = 0;
    for (int i = 7; i >= 0; i--) {
        r = (r << 1) ^ ((r >> 7) * 0x11D);
        if (b >> i & 1) r ^= a;
    }
    return (uint8_t)r;
}

// The error correction bytes of one block: the remainder of data * x^n divided by (x - 1)(x - 2)(x - 4)...
static void rs_remainder(const uint8_t *data, int len, uint8_t *ec, int n) {
    uint8_t gen[32] = {0};   // the divisor without its leading 1, highest power first
    gen[n - 1] = 1;
    for (int i = 0, root = 1; i < n; i++, root = gf_mul((uint8_t)root, 2))
        for (int k = 0; k < n; k++) gen[k] = (uint8_t)(gf_mul(gen[k], (uint8_t)root) ^ (k + 1 < n ? gen[k + 1] : 0));
    memset(ec, 0, (size_t)n);
    for (int i = 0; i < len; i++) {
        const uint8_t f = data[i] ^ ec[0];
        memmove(ec, ec + 1, (size_t)n - 1);
        ec[n - 1] = 0;
        for (int k = 0; k < n; k++) ec[k] ^= gf_mul(gen[k], f);
    }
}

static void finder(Work *w, int cx, int cy) {   // the 7 x 7 corner square with its white rim
    for (int dy = -4; dy <= 4; dy++)
        for (int dx = -4; dx <= 4; dx++) {
            const int x = cx + dx, y = cy + dy, r = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
            if (x >= 0 && x < w->q->side && y >= 0 && y < w->q->side) put(w, x, y, r != 2 && r != 4);
        }
}

// The 15 format bits (level M is 0, then the mask) with their check bits, in both places.
static void format_bits(Work *w, int mask) {
    const int s = w->q->side;
    int rem = mask;
    for (int i = 0; i < 10; i++) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    const int bits = (mask << 10 | rem) ^ 0x5412;
    for (int i = 0; i < 15; i++) {
        const int b = bits >> i & 1;
        if (i < 8) put(w, 8, i < 6 ? i : i + 1, b), put(w, s - 1 - i, 8, b);
        else put(w, i == 8 ? 7 : 14 - i, 8, b), put(w, 8, s - 15 + i, b);
    }
    put(w, 8, s - 8, 1);   // always dark
}

static void fixed_patterns(Work *w, int version) {
    const int s = w->q->side;
    for (int i = 0; i < s; i++) put(w, 6, i, i % 2 == 0), put(w, i, 6, i % 2 == 0);
    finder(w, 3, 3), finder(w, s - 4, 3), finder(w, 3, s - 4);
    if (version > 1)   // the 5 x 5 alignment square, near the corner without a finder
        for (int dy = -2; dy <= 2; dy++)
            for (int dx = -2; dx <= 2; dx++)
                put(w, s - 7 + dx, s - 7 + dy, (abs(dx) > abs(dy) ? abs(dx) : abs(dy)) != 1);
    format_bits(w, 0);   // reserves the places; the chosen mask's bits come last
}

// The data's bits in columns two modules wide, from the right, up and down by turns, around the fixed modules.
static void place(Work *w, const uint8_t *code, int len) {
    const int s = w->q->side;
    int bit = 0, up = 1;
    for (int right = s - 1; right > 0; right -= 2, up = !up) {
        if (right == 6) right = 5;   // the timing column holds no data
        for (int i = 0; i < s; i++)
            for (int x = right; x > right - 2; x--) {
                const int y = up ? s - 1 - i : i;
                if (w->fixed[y][x]) continue;
                w->q->dark[y][x] = bit < len * 8 && (code[bit >> 3] >> (7 - (bit & 7)) & 1);
                bit++;
            }
    }
}

static void apply_mask(Work *w, int mask) {   // twice takes it off again
    for (int y = 0; y < w->q->side; y++)
        for (int x = 0; x < w->q->side; x++) {
            int flip = 0;
            switch (mask) {
            case 0: flip = (x + y) % 2 == 0; break;
            case 1: flip = y % 2 == 0; break;
            case 2: flip = x % 3 == 0; break;
            case 3: flip = (x + y) % 3 == 0; break;
            case 4: flip = (x / 3 + y / 2) % 2 == 0; break;
            case 5: flip = x * y % 2 + x * y % 3 == 0; break;
            case 6: flip = (x * y % 2 + x * y % 3) % 2 == 0; break;
            case 7: flip = ((x + y) % 2 + x * y % 3) % 2 == 0; break;
            }
            if (flip && !w->fixed[y][x]) w->q->dark[y][x] ^= 1;
        }
}

// How hard the code is to read, by the standard's four rules: long runs, 2 x 2 blocks, shapes like a corner square, and an
// uneven share of black.
static int penalty(const QrCode *q) {
    const int s = q->side;
    int sum = 0, dark = 0;
    for (int turn = 0; turn < 2; turn++)   // rows, then columns
        for (int y = 0; y < s; y++) {
            int run = 0, last = -1;
            unsigned seen = 0;
            for (int x = 0; x < s; x++) {
                const int d = turn ? q->dark[x][y] : q->dark[y][x];
                run = d == last ? run + 1 : 1, last = d;
                if (run == 5) sum += 3;
                else if (run > 5) sum++;
                seen = (seen << 1 | (unsigned)d) & 0x7FF;
                if (x >= 10 && (seen == 0x5D0 || seen == 0x05D)) sum += 40;   // 1011101 with four white beside it
            }
        }
    for (int y = 0; y < s; y++)
        for (int x = 0; x < s; x++) {
            const int d = q->dark[y][x];
            dark += d;
            if (x && y && d == q->dark[y][x - 1] && d == q->dark[y - 1][x] && d == q->dark[y - 1][x - 1]) sum += 3;
        }
    return sum + abs(dark * 20 - s * s * 10) / (s * s) * 10;
}

int qr_encode(QrCode *q, const char *text) {
    const int len = (int)strnlen(text, QR_TEXT_MAX + 1);
    memset(q, 0, sizeof *q);
    if (len > QR_TEXT_MAX) return 0;
    int v = 1;
    while (len + 2 > kVersion[v].data) v++;   // 4 bits of kind, 8 of length, 4 of end around the bytes
    const int data = kVersion[v].data, blocks = kVersion[v].blocks, ec = kVersion[v].ec;

    uint8_t raw[108];   // the kind (0100: bytes), the length, the text, the end, then filler
    raw[0] = (uint8_t)(0x40 | len >> 4), raw[1] = (uint8_t)(len << 4);
    for (int i = 0; i < len; i++) {
        const uint8_t c = (uint8_t)text[i];
        raw[i + 1] |= c >> 4;
        raw[i + 2] = (uint8_t)(c << 4);
    }
    for (int i = len + 2; i < data; i++) raw[i] = (i - len) % 2 == 0 ? 0xEC : 0x11;

    // each block's check bytes, and the blocks' bytes taken by turns
    uint8_t code[172];
    const int each = data / blocks;
    for (int b = 0; b < blocks; b++) {
        uint8_t check[32];
        rs_remainder(raw + b * each, each, check, ec);
        for (int i = 0; i < each; i++) code[i * blocks + b] = raw[b * each + i];
        for (int i = 0; i < ec; i++) code[data + i * blocks + b] = check[i];
    }

    q->side = 17 + 4 * v;
    Work w = {q, {{0}}};
    fixed_patterns(&w, v);
    place(&w, code, data + blocks * ec);
    int best = 0, least = -1;
    for (int m = 0; m < 8; m++) {
        apply_mask(&w, m), format_bits(&w, m);
        const int p = penalty(q);
        if (least < 0 || p < least) least = p, best = m;
        apply_mask(&w, m);
    }
    apply_mask(&w, best), format_bits(&w, best);
    return q->side;
}
