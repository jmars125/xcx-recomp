// A game's end of its connection to a co-op relay (docs/sim-online/relay.md): a server that runs the hub of a room
// whose members can't reach each other directly. It asks the relay for a link, proves with it that it knows the room
// (or, to open one, the server's key), and carries what the game and the hub say to each other. What the members say to
// each other doesn't go through here: the relay forwards that unread, as any hub does.
//
// Nothing here opens a socket, starts a thread or reads a clock, as with the link it is built on (coop_link.h). The
// functions of one CoopRelay are called by one thread at a time.
#ifndef COOP_RELAY_H
#define COOP_RELAY_H

#include <stddef.h>
#include <stdint.h>

#include "coop_link.h"

enum {
    COOP_RELAY_ROOM_ID = 16,    // characters of a room id, five random bits each (coop_invite.h)
    COOP_RELAY_NAME = 16,       // bytes of the name a room has at the relay
    COOP_RELAY_SECRET = 32,     // and of the secret of the links to it
    COOP_RELAY_KEY_MIN = 8,     // characters of a server's key
    COOP_RELAY_KEY_MAX = 64,
};

enum {
    COOP_RELAY_ASKING = 1,      // waits for the relay's word that a link may begin
    COOP_RELAY_LINKING,
    COOP_RELAY_OPENING,         // the link is up, and the relay is asked to open the room
    COOP_RELAY_UP,              // the hub hears coop_relay_send
    COOP_RELAY_DENIED,          // the relay said no: `reason`
    COOP_RELAY_REFUSED,         // the relay holds another secret or key, or somebody on the way made it look so
    COOP_RELAY_BROKEN,          // the link failed. Another try, from another port, may work
};

// The relay's reasons for a no.
enum { COOP_RELAY_NO_ROOM = 1, COOP_RELAY_BUSY, COOP_RELAY_NO_SPACE, COOP_RELAY_NOT_OFFERED };

// What a game makes from a room id. The id itself is never sent, not even to the relay.
typedef struct {
    uint8_t name[COOP_RELAY_NAME], secret[COOP_RELAY_SECRET];
} CoopRelayKeys;

typedef struct {
    const CoopRelayKeys *keys;  // these two are read as long as the CoopRelay is used
    const char *key;            // to open the room, the server's key (coop_relay_key_ok); NULL to join it
    uint8_t capacity;           // to open it: its seats,
    uint16_t generation;        // its generation,
    uint64_t nonce;             // and the nonce of the HELLO its creator will say
    void (*send)(void *context, const uint8_t *datagram, size_t size);  // one datagram to the relay's address
    int (*random)(void *out, size_t size);      // the OS's random source; 1 on success (plat_random)
    void *context;
} CoopRelayConfig;

typedef struct {
    CoopRelayConfig config;
    int state;                  // COOP_RELAY_ASKING ..; 0 before coop_relay_begin
    unsigned reason;            // of COOP_RELAY_DENIED
    CoopLink *link;
    uint64_t nonce, cookie;
    uint64_t said;              // when it last asked, or asked for the room
    uint64_t no_at, alert_at;   // when the first open NO and the first open alert of this try came; 0: none
    uint32_t sequence;
} CoopRelay;

// 100,000 rounds, so that somebody who saw a room's name can't try out ids at any speed: some 30 ms on a desktop, 70 on
// a Steam Deck. Not on a thread that draws. 0 when `room_id` isn't COOP_RELAY_ROOM_ID characters long.
int coop_relay_keys(const char *room_id, CoopRelayKeys *out);
int coop_relay_key_ok(const char *key);     // 1 for a server key of a possible length

// Begins a try, in place of the one before. 0 without random numbers.
int coop_relay_begin(CoopRelay *relay, const CoopRelayConfig *config, uint64_t now_ms);
void coop_relay_close(CoopRelay *relay);    // frees the link and wipes its keys; the relay is not told

void coop_relay_tick(CoopRelay *relay, uint64_t now_ms);    // several times a second

// What follows the header of a datagram that the relay sent as its own (LINK, src 0, dst 0). Returns the size of the
// hub's datagram that it held, now in out, or 0.
size_t coop_relay_receive(CoopRelay *relay, const uint8_t *body, size_t size, uint64_t now_ms,
                          uint8_t out[COOP_LINK_MESSAGE]);

// A CONTROL datagram for the hub. 0 while the link is not up.
int coop_relay_send(CoopRelay *relay, const uint8_t *datagram, size_t size);

// The creator says whether a joiner's seat counts. There is no answer: what the hub says next shows it, so it is
// repeated until then.
int coop_relay_seat(CoopRelay *relay, unsigned peer, unsigned seating, uint16_t generation, int yes);

#endif
