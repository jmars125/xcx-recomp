// The co-op transport: one game's end of a room (docs/sim-online/transport.md). It joins the room at the hub, sends
// and receives whole messages for the layers above, and tells them who is in the room. Below it are the datagram
// (coop_wire.h), the hub (coop_hub.h) and a backend that moves datagrams; `loopback` is the one backend so far.
//
// The plan's names (issue #396) and these: tp_open, tp_send, tp_budget, tp_poll, tp_close are coop_tp_open and so on,
// with a handle, since a test runs several transports in one process.
//
// Threads. A transport has a thread of its own that receives, answers the hub and sends the keep-alive, so a game
// that is loading stays in the room. The game that created the room also runs the hub, on a second thread. Every
// function here is called from one thread, the game's; the callback of coop_tp_poll runs on it too, and calls none of
// them but coop_tp_send and coop_tp_budget: coop_tp_close in particular frees what the poll is still reading.
#ifndef COOP_TRANSPORT_H
#define COOP_TRANSPORT_H

#include <stddef.h>
#include <stdint.h>

#include "coop_hub.h"

enum {
    COOP_TP_LOOPBACK = 1,   // UDP on 127.0.0.1, unencrypted: games on one computer
};

enum {
    COOP_TP_PACKET = 1400,    // the packet capacity the game is told: what it fills each of its packets to
    COOP_TP_DATAGRAM = 1200,  // the longest datagram sent, header included; a longer message is split
    COOP_TP_BUDGET = 0x200,   // the game's packets one destination takes per pass (the original's own number)
    // Datagrams and room events kept between two polls; more datagrams are dropped and counted. It holds what every
    // other member can send this game in one pass: their full budgets, each packet in two datagrams.
    COOP_TP_QUEUE = (COOP_MAX_PEERS - 1) * COOP_TP_BUDGET * 2,
    // The receive and the send buffer asked of the OS for each socket, in bytes: the same pass. The OS may give less
    // (docs/sim-online/transport.md, "The loopback backend").
    COOP_TP_SOCKET_BUFFER = COOP_TP_QUEUE * COOP_TP_DATAGRAM,
};

// Why a room ended for this game: one of the hub's reasons (COOP_HUB_LEFT ..), or one of these.
enum {
    COOP_TP_NO_ANSWER = 16,   // the hub never answered, or stopped answering, for loss_ms
    COOP_TP_FULL = 17,        // the hub had no seat (it holds a seat for a few seconds after a member left)
    COOP_TP_OVERRUN = 18,     // the game polled nothing while COOP_TP_QUEUE room events came: one could not be kept,
                              // so the game's view of the room could not be made right again. The hub was told END
};

typedef struct {
    uint8_t backend;        // COOP_TP_LOOPBACK
    uint8_t create;         // 1: create the room and run its hub; 0: join the room at `port`
    uint8_t capacity;       // create: seats, 2 to COOP_MAX_PEERS
    uint8_t generation_set; // create: 1 to open the room as `generation` (a room's next session); 0 picks at random
    uint16_t generation;
    uint16_t port;          // the hub's port on this computer; create with 0 lets the OS pick (coop_tp_port)
    uint32_t alive_ms;      // the keep-alive's period; 0: 1,000. Less than loss_ms
    uint32_t loss_ms;       // silence after which a member, or the hub, is given up; 0: 10,000
    uint32_t hold_ms;       // create: how long a left seat stays taken; 0: 5,000 (the hub's "no hold" is not offered)
} CoopTpConfig;

enum {
    COOP_TP_JOINED = 1,     // this game has its seat: `peer` is its peer id, `creator` the room's creator. The first
                            // event, unless the join fails: then COOP_TP_ENDED is the only one
    COOP_TP_PEER_JOINED,    // another member: `peer`
    COOP_TP_PEER_LEFT,      // `peer` left: `reason` (a COOP_HUB_ reason; 0 when the hub's notice was lost)
    COOP_TP_ENDED,          // the room is over for this game: `reason`. Nothing follows, and the poll that reports
                            // it returns; close the transport after that poll, not from the callback
    COOP_TP_MESSAGE,        // a whole message from `peer`: `kind`, `bytes`, `size`; `to_all` when it was sent to all
};

typedef struct {
    uint8_t type;           // COOP_TP_JOINED ..
    uint8_t peer;
    uint8_t creator;
    uint8_t reason;
    uint8_t kind;           // COOP_WIRE_CARRIER, COOP_WIRE_STATE or COOP_WIRE_LINK
    uint8_t to_all;
    const uint8_t *bytes;   // valid during the callback
    size_t size;
} CoopTpEvent;

typedef void (*CoopTpPoll)(void *context, const CoopTpEvent *event);

typedef struct CoopTp CoopTp;

// Opens a socket, starts the threads and begins to join; the answer comes as COOP_TP_JOINED or COOP_TP_ENDED from a
// later coop_tp_poll. NULL when the config is unusable (alive_ms not less than loss_ms included) or the OS refuses
// (the hub's port is taken).
CoopTp *coop_tp_open(const CoopTpConfig *config);

// Sends one message of at most COOP_WIRE_MESSAGE_MAX bytes to member `dst`, or to every other member with dst 0
// (COOP_WIRE_STATE only). 1 when every datagram of it was handed to the OS; delivery is not promised. 0 before
// COOP_TP_JOINED, after COOP_TP_ENDED, for a dst that is no member, and for a message too long.
int coop_tp_send(CoopTp *tp, unsigned dst, unsigned kind, const void *bytes, size_t size);

// How many more of the game's packets `dst` takes in this pass: COOP_TP_BUDGET less the COOP_WIRE_CARRIER messages
// sent to it since the last coop_tp_poll. 0 for a dst that is no member. The game's network backend answers the
// game's question "how many packets may I build for this station" with it.
unsigned coop_tp_budget(const CoopTp *tp, unsigned dst);

// Hands over, in the order they happened, every room event and whole message since the last call, and begins the
// next pass of the budget. Once per frame. COOP_TP_ENDED comes after everything that was received before the end.
void coop_tp_poll(CoopTp *tp, CoopTpPoll callback, void *context);

// Leaves the room (the creator's leaving ends it for everyone), stops the threads and frees tp. Not from the callback
// of coop_tp_poll.
void coop_tp_close(CoopTp *tp);

unsigned coop_tp_self(const CoopTp *tp);         // this game's peer id; 0 before COOP_TP_JOINED was polled
unsigned coop_tp_creator(const CoopTp *tp);      // the creator's; 0 as above
unsigned coop_tp_roster(const CoopTp *tp);       // bit (id - 1) for each member the game was told of
unsigned coop_tp_generation(const CoopTp *tp);   // the room's generation; 0 as above
unsigned coop_tp_port(const CoopTp *tp);         // the hub's port
uint64_t coop_tp_overflowed(const CoopTp *tp);   // datagrams dropped because COOP_TP_QUEUE were waiting for a poll

#endif
