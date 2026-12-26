// The invite's text (coop_invite.h). The alphabet has no I, L, O and U, so that no two of its characters look alike and
// few words come out. First a character for the kind, then the secret, the addresses, a room id and a check:
//
//   kind      1 character    D, E or F: a room in the creator's game at 1, 2 or 3 addresses. R: a room at a relay, with
//                            that one's address. Always a letter, so an invite is never mistaken for the port that
//                            names a room on one computer
//   secret    8 characters   40 bits
//   addresses 10, 20 or 29   48 bits each, the rest of the last character zero
//   room id   16 characters  80 bits; only with R
//   check     2 characters   10 bits over all before them: one wrong character, or two neighbours
//                            swapped, is always noticed
//
// and a hyphen after every fifth character.
#include "coop_invite.h"

#include <string.h>

static const char alphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
enum { KIND = 13, KIND_RELAY = 24, CHECK = 2, GROUP = 5, PLAIN_MAX = 1 + COOP_INVITE_SECRET + 29 + CHECK };

_Static_assert(COOP_INVITE_MAX == PLAIN_MAX + (PLAIN_MAX - 1) / GROUP, "the longest invite");
_Static_assert(COOP_INVITE_ROOM == 2 * COOP_INVITE_SECRET, "coop_invite_room makes two halves");

static int value_of(char c) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c == 'O') c = '0';
    if (c == 'I' || c == 'L') c = '1';
    const char *at = c ? strchr(alphabet, c) : NULL;
    return at ? (int)(at - alphabet) : -1;
}

// An address a room may be at: not 0.x, and nothing from 224 up (multicast, reserved, broadcast). Loopback is one, for
// two copies on a computer without a network.
static int usable(uint64_t address) {
    unsigned first = (unsigned)(address >> 40);
    return first >= 1 && first < 224 && (address & 0xffff) && address >> 48 == 0;
}

// The characters as a polynomial over GF(32), at 1 and at 2. One wrong character changes both values. Two swapped
// characters change the second, unless they are a multiple of 31 places apart.
static unsigned times2(unsigned v) { return (v << 1 ^ (v & 16 ? 0x25 : 0)) & 31; }
static void check_of(const uint8_t *v, size_t n, uint8_t out[CHECK]) {
    unsigned a = 0, b = 0;      // Horner's rule at 2 and at 1
    for (size_t i = 0; i < n; i++) a = times2(a) ^ v[i], b ^= v[i];
    out[0] = (uint8_t)a, out[1] = (uint8_t)b;
}

int coop_invite_put(const CoopInvite *in, char out[COOP_INVITE_MAX + 1]) {
    uint8_t v[PLAIN_MAX];
    size_t n = 0;
    out[0] = 0;
    if (in->count < 1 || in->count > (*in->room ? 1 : COOP_INVITE_ADDRESSES)) return 0;
    v[n++] = (uint8_t)(*in->room ? KIND_RELAY : KIND + in->count - 1);
    for (int i = 0; i < COOP_INVITE_SECRET; i++) {
        int c = value_of(in->secret[i]);
        if (c < 0) return 0;
        v[n++] = (uint8_t)c;
    }
    unsigned bits = 0, have = 0;
    for (unsigned i = 0; i < in->count; i++) {
        if (!usable(in->address[i])) return 0;
        for (int shift = 40; shift >= 0; shift -= 8) {
            bits = bits << 8 | (unsigned)(in->address[i] >> shift & 0xff), have += 8;
            while (have >= 5) have -= 5, v[n++] = (uint8_t)(bits >> have & 31);
        }
    }
    if (have) v[n++] = (uint8_t)(bits << (5 - have) & 31);
    for (int i = 0; i < COOP_INVITE_ROOM && *in->room; i++) {
        int c = value_of(in->room[i]);
        if (c < 0) return 0;
        v[n++] = (uint8_t)c;
    }
    check_of(v, n, v + n);
    n += CHECK;
    for (size_t i = 0; i < n; i++) {
        if (i && i % GROUP == 0) *out++ = '-';
        *out++ = alphabet[v[i]];
    }
    *out = 0;
    return 1;
}

int coop_invite_get(const char *text, CoopInvite *out) {
    uint8_t v[PLAIN_MAX], check[CHECK];
    size_t n = 0;
    memset(out, 0, sizeof *out);
    for (; text && *text; text++) {
        if (*text == '-' || *text == ' ') continue;
        int c = value_of(*text);
        if (c < 0 || n == sizeof v) return 0;
        v[n++] = (uint8_t)c;
    }
    int relay = n && v[0] == KIND_RELAY;
    if (!n || (!relay && (v[0] < KIND || v[0] >= KIND + COOP_INVITE_ADDRESSES))) return 0;
    unsigned count = relay ? 1 : v[0] - KIND + 1u;
    size_t body = 1 + COOP_INVITE_SECRET + (count * 48 + 4) / 5 + (relay ? COOP_INVITE_ROOM : 0);
    if (n != body + CHECK) return 0;
    check_of(v, body, check);
    if (memcmp(check, v + body, CHECK)) return 0;
    uint64_t address[COOP_INVITE_ADDRESSES];
    unsigned bits = 0, have = 0;
    size_t at = 1 + COOP_INVITE_SECRET;
    for (unsigned i = 0; i < count; i++) {
        address[i] = 0;
        for (int k = 0; k < 6; k++) {
            while (have < 8) bits = bits << 5 | v[at++], have += 5;
            have -= 8, address[i] = address[i] << 8 | (bits >> have & 0xff);
        }
        if (!usable(address[i])) return 0;
    }
    if (bits & ((1u << have) - 1)) return 0;
    out->count = count;
    memcpy(out->address, address, count * sizeof *address);
    for (int i = 0; i < COOP_INVITE_SECRET; i++) out->secret[i] = alphabet[v[1 + i]];
    for (int i = 0; i < COOP_INVITE_ROOM && relay; i++) out->room[i] = alphabet[v[at + (size_t)i]];
    return 1;
}

void coop_invite_secret(const uint8_t random[5], char out[COOP_INVITE_SECRET + 1]) {
    uint64_t bits = 0;
    for (int i = 0; i < 5; i++) bits = bits << 8 | random[i];
    for (int i = 0; i < COOP_INVITE_SECRET; i++) out[i] = alphabet[bits >> (5 * i) & 31];
    out[COOP_INVITE_SECRET] = 0;
}

void coop_invite_room(const uint8_t random[10], char out[COOP_INVITE_ROOM + 1]) {
    coop_invite_secret(random, out), coop_invite_secret(random + 5, out + COOP_INVITE_SECRET);
}

int coop_invite_secret_get(const char *text, char out[COOP_INVITE_SECRET + 1]) {
    out[0] = 0;
    if (strlen(text) != COOP_INVITE_SECRET) return 0;
    for (int i = 0; i < COOP_INVITE_SECRET; i++)
        if (value_of(text[i]) < 0) return 0;
    for (int i = 0; i < COOP_INVITE_SECRET; i++) out[i] = alphabet[value_of(text[i])];
    out[COOP_INVITE_SECRET] = 0;
    return 1;
}

// A decimal number up to `max` at *text, which goes past it; -1 when there is none.
static long number(const char **text, long max) {
    const char *p = *text;
    long v = 0;
    while (*p >= '0' && *p <= '9' && v <= max) v = v * 10 + (*p++ - '0');
    if (p == *text || v > max) return -1;
    *text = p;
    return v;
}

uint64_t coop_invite_address(const char *text, unsigned port, size_t *used) {
    const char *p = text;
    uint64_t ip4 = 0;
    *used = 0;
    for (int i = 0; i < 4; i++) {
        if (i && *p++ != '.') return 0;
        long v = number(&p, 255);
        if (v < 0) return 0;
        ip4 = ip4 << 8 | (uint64_t)v;
    }
    if (*p == ':') {
        p++;
        long v = number(&p, 65535);
        if (v < 1) return 0;
        port = (unsigned)v;
    }
    *used = (size_t)(p - text);
    uint64_t address = ip4 << 16 | (port & 0xffff);
    return usable(address) ? address : 0;
}
