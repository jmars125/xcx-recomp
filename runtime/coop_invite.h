// The invite to a co-op room on other computers (docs/sim-online/invite.md): a short text a player sends a friend. It
// holds the room's secret and the addresses its creator may be reached at, or the address of a relay server and the id
// the room has there. Pure text in and out; no socket.
#ifndef COOP_INVITE_H
#define COOP_INVITE_H

#include <stddef.h>
#include <stdint.h>

enum {
    COOP_INVITE_ADDRESSES = 3,
    COOP_INVITE_SECRET = 8,         // characters, five random bits each
    COOP_INVITE_ROOM = 16,          // characters of a room's id at a relay, five random bits each
    COOP_INVITE_MAX = 47,           // the longest invite, hyphens included
};

typedef struct {
    unsigned count;                             // of `address`: 1 to COOP_INVITE_ADDRESSES
    uint64_t address[COOP_INVITE_ADDRESSES];    // plat_udp_address's form: IPv4 << 16 | port
    char secret[COOP_INVITE_SECRET + 1];        // from the invite's alphabet, upper case
    char room[COOP_INVITE_ROOM + 1];            // the same. Empty, or the room is at a relay: the one address is its
} CoopInvite;

// Writes the invite's text, at most COOP_INVITE_MAX characters and a NUL. 0 when the invite is none: no address, one
// that no computer has, a port 0, a secret that is not COOP_INVITE_SECRET characters of the alphabet, or a room id that
// is neither empty nor COOP_INVITE_ROOM of them, or that comes with more than one address.
int coop_invite_put(const CoopInvite *in, char out[COOP_INVITE_MAX + 1]);

// Reads what a player typed or pasted: letters of either case, hyphens and spaces anywhere, O for 0 and I or L for 1.
// 0, with `out` zeroed, for anything that is no invite, a mistyped one included.
int coop_invite_get(const char *text, CoopInvite *out);

// A secret from 5 random bytes, and a player's own one from the settings made canonical (0 when it is none).
void coop_invite_secret(const uint8_t random[5], char out[COOP_INVITE_SECRET + 1]);
int coop_invite_secret_get(const char *text, char out[COOP_INVITE_SECRET + 1]);
void coop_invite_room(const uint8_t random[10], char out[COOP_INVITE_ROOM + 1]);    // a room id from 10

// An address as people write it, "a.b.c.d" or "a.b.c.d:port" (`port` when it names none). 0 when it is none, or one no
// other computer can be reached at. `text` need not end there: the length read is in *used.
uint64_t coop_invite_address(const char *text, unsigned port, size_t *used);

#endif
