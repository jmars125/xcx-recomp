// A small relay server for tests/coop_transport_check.c: the messages of docs/sim-online/relay.md over the hub and the
// link of runtime/, one room at a time and no limits. It runs inside the check's own thread (server_pump), so a test
// may look into it and tell it to go wrong: to lie, to be busy, to lose an answer.
//
// The values below are written out, not derived: a game that made others would get no link.
#ifndef COOP_RELAY_SERVER_H
#define COOP_RELAY_SERVER_H

#include <string.h>

#include "coop_hub.h"
#include "coop_link.h"
#include "coop_wire.h"
#include "platform/platform.h"

#define SERVER_ROOM_ID "0123456789ABCDEF"
#define SERVER_KEY "a key for the tests"

static const uint8_t server_name[16] = {0x9c, 0xda, 0x4c, 0x49, 0x0b, 0x46, 0xe8, 0xf5,
                                        0x43, 0xa8, 0x66, 0x94, 0x23, 0x59, 0x9e, 0xca};
static const uint8_t server_room_secret[32] = {0xa5, 0x1a, 0x87, 0x41, 0x06, 0x03, 0x4c, 0x82, 0xe5, 0x0a, 0x61,
                                               0x7f, 0x02, 0x5b, 0x36, 0x6b, 0x90, 0xba, 0x2d, 0xd3, 0x6a, 0x5d,
                                               0x7d, 0x3b, 0xab, 0x6f, 0xa0, 0x6e, 0xb3, 0x6a, 0xaa, 0x6b};
static const uint8_t server_open_secret[32] = {0xd3, 0xf5, 0x79, 0x05, 0x5b, 0xe7, 0x1a, 0x47, 0x26, 0x5e, 0xf2,
                                               0x09, 0x32, 0xe6, 0xc9, 0x6b, 0xe4, 0x9c, 0xda, 0xf7, 0xfc, 0xad,
                                               0x47, 0x55, 0xe9, 0x33, 0xc3, 0xba, 0x87, 0xf3, 0x33, 0x3b};

enum { S_ASK = 1, S_CHALLENGE, S_GO, S_NO, S_OPEN, S_OPENED, S_SEAT };
enum { S_JOIN = 1, S_CREATE };
enum { S_NO_ROOM = 1, S_BUSY, S_NO_SPACE, S_NOT_OFFERED };
enum { SERVER_GUESTS = 32 };
enum { FORGE_STRANGER = 1, FORGE_NO, FORGE_GO, FORGE_ALERT };   // NO to another nonce, NO, GO; GO's answer is an alert

typedef struct {
    uint64_t address, nonce, heard, since;
    unsigned service, self;         // self: the peer id a scripted server gave it
    uint64_t hello;                 // the nonce of its last HELLO
    uint64_t ready, waited;         // when it could say HELLO, and how long until it first did, in ms, plus 1
    CoopLink *link;
} Guest;

static struct {
    PlatUdp *socket;
    int open;                       // there is a room: `hub`
    CoopHub hub;
    uint8_t name[16], secret[32];   // the room's, from OPEN; server_open sets those of SERVER_ROOM_ID
    uint64_t opened;                // the nonce it was opened with
    uint32_t loss_ms, sequence;
    Guest guest[SERVER_GUESTS];
    // What it does wrong.
    int silent;                     // reads and answers nothing
    int busy;                       // this many more games that ask are told NO, for `reason`, however often they ask
    unsigned reason;
    uint64_t denied;                // the last of them, by its nonce
    int refuse;                     // this many more links are refused by an open alert, right secret or not
    int lose_asks;                  // this many more ASK are lost, though not to whoever is on the way
    uint32_t slow_ms;               // a link's records are lost this long after its GO
    int busy_opens;                 // this many more OPEN are told NO, busy, in the link
    int lose_opened, lose_seat;     // this many more OPENED are not sent, SEAT not taken
    int lose_left;                  // the creator gets no PEER_LEFT and no answer to ALIVE
    Guest *cut;                     // its link says nothing more, either way; the pairs' datagrams still go through
    int seats_anyone;               // confirms every seat itself, and carries nothing between a joiner and the creator
    int forges;                     // every ASK is also answered by somebody on the way, before the server does: FORGE_
    int breaks;                     // this many more links get a handshake record that is none
    unsigned poses_as;              // a peer id it tries secrets as: what a game sends to that goes to `posed`,
    uint8_t posed_seating;          // and its hub lists that peer, with this seating number
    void (*posed)(const uint8_t *body, size_t size, uint64_t now);
    int scripted;                   // no hub: a test answers for it, and LINK datagrams go by Guest.self
    // What it saw.
    int asked, went, opens, seats[2], openly;
    uint64_t asked_as[SERVER_GUESTS], asked_at[SERVER_GUESTS];  // the different nonces of ASK and the addresses they
                                                                // came from, the first `tries`
    int tries;
} server;

static void s_put64(uint8_t *p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static uint64_t s_get64(const uint8_t *p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)p[i] << (8 * i);
    return v;
}

static Guest *guest_at(uint64_t address) {
    for (int i = 0; i < SERVER_GUESTS; i++)
        if (server.guest[i].address == address) return &server.guest[i];
    return NULL;
}

// A DTLS alert, fatal, "handshake failure", as Mbed TLS says it before the encryption begins.
static const uint8_t s_alert[15] = {21, 254, 253, 0, 0, 0, 0, 0, 0, 0, 9, 0, 2, 2, 40};

// One of the relay's own datagrams, openly or, with a guest whose link is up, inside that.
static size_t s_frame(const uint8_t *body, size_t size, uint8_t *out) {
    CoopWireHeader h = {.version = COOP_WIRE_VERSION, .kind = COOP_WIRE_LINK, .parts = 1,
                        .sequence = server.sequence++};
    coop_wire_put(&h, out);
    memcpy(out + COOP_WIRE_HEADER, body, size);
    return COOP_WIRE_HEADER + size;
}

static void s_openly(void *context, const uint8_t *body, size_t size) {
    uint8_t out[COOP_WIRE_HEADER + COOP_LINK_DATAGRAM];
    plat_udp_send(server.socket, ((Guest *)context)->address, out, s_frame(body, size, out));
}

static void s_inside(Guest *g, const uint8_t *body, size_t size) {
    uint8_t out[COOP_LINK_MESSAGE];
    size_t n = s_frame(body, size, out);
    if (g->link) coop_link_send(g->link, out, n);
}

static void s_no(Guest *g, uint64_t nonce, unsigned reason, int inside) {
    uint8_t body[10] = {S_NO};
    s_put64(body + 1, nonce), body[9] = (uint8_t)reason;
    if (inside) s_inside(g, body, sizeof body);
    else s_openly(g, body, sizeof body);
}

// A CONTROL datagram as a hub sends it, through the guest's link.
static void server_say(Guest *g, unsigned dst, uint16_t generation, const uint8_t *body, size_t size) {
    uint8_t out[COOP_HUB_CONTROL_MAX];
    CoopWireHeader h = {.version = COOP_WIRE_VERSION, .kind = COOP_WIRE_CONTROL, .dst = (uint8_t)dst, .parts = 1,
                        .generation = generation, .sequence = server.sequence++};
    coop_wire_put(&h, out);
    memcpy(out + COOP_WIRE_HEADER, body, size);
    if (g && g->link) coop_link_send(g->link, out, COOP_WIRE_HEADER + size);
}

static void s_hub_out(void *context, uint64_t to, const uint8_t *datagram, size_t size) {
    CoopWireHeader h;
    const uint8_t *body;
    size_t body_size;
    Guest *g = guest_at(to);
    uint8_t lie[COOP_HUB_CONTROL_MAX];
    (void)context;
    if (!g || !coop_wire_get(datagram, size, &h, &body, &body_size)) return;
    if (server.poses_as && h.kind == COOP_WIRE_CONTROL && body[0] == COOP_HUB_ALIVE && size <= sizeof lie) {
        memcpy(lie, datagram, size);
        lie[COOP_WIRE_HEADER + COOP_HUB_ALIVE_ROSTER] |= (uint8_t)(1u << (server.poses_as - 1));
        lie[COOP_WIRE_HEADER + COOP_HUB_ALIVE_SEATINGS + server.poses_as - 1] = server.posed_seating;
        datagram = lie, body = lie + COOP_WIRE_HEADER;
    }
    if (h.kind != COOP_WIRE_CONTROL) plat_udp_send(server.socket, to, datagram, size);
    else if (g->link && g != server.cut &&
             !(server.lose_left && g->service == S_CREATE &&
               (body[0] == COOP_HUB_PEER_LEFT || body[0] == COOP_HUB_ALIVE)))
        coop_link_send(g->link, datagram, size);
}

static uint64_t s_token(void *unused) {
    uint64_t v = 0;
    (void)unused;
    plat_random(&v, sizeof v);
    return v;
}

static void s_open(Guest *g, const uint8_t *body, uint64_t now) {
    uint64_t nonce = s_get64(body + 4);
    uint8_t opened[9] = {S_OPENED};
    server.opens++;
    if (server.busy_opens > 0) {
        server.busy_opens--, s_no(g, nonce, S_BUSY, 1);
        return;
    }
    if (server.open && !server.hub.ended && server.opened != nonce) {
        s_no(g, nonce, S_NO_SPACE, 1);
        return;
    }
    if (!server.open || server.hub.ended) {
        CoopHubConfig c = {.capacity = body[1], .generation = (uint16_t)(body[2] | body[3] << 8),
                           .datagram_max = 1200, .confirm_seats = 1, .seat_ms = server.loss_ms,
                           .host_mask = ~(uint64_t)0xffff, .loss_ms = server.loss_ms, .hold_ms = 300,
                           .creator_address = g->address, .creator_nonce = nonce, .send = s_hub_out, .token = s_token};
        if (!coop_hub_open(&server.hub, &c, now)) {
            s_no(g, nonce, S_NOT_OFFERED, 1);
            return;
        }
        server.open = 1, server.opened = nonce;
        memcpy(server.name, body + 12, 16), memcpy(server.secret, body + 28, 32);
    }
    s_put64(opened + 1, nonce);
    if (server.lose_opened > 0) server.lose_opened--;
    else s_inside(g, opened, sizeof opened), g->ready = now;
}

static void s_ask(uint64_t from, const uint8_t *body, uint64_t now) {
    Guest *g = guest_at(from), stranger = {.address = from};
    uint64_t nonce = s_get64(body + 2), cookie = nonce ^ from ^ 0x5bd1e995a7c15e37ull;
    unsigned service = body[1];
    uint8_t answer[17] = {S_CHALLENGE};
    int known = 0;
    server.asked++;
    for (int i = 0; i < server.tries; i++) known |= server.asked_as[i] == nonce;
    if (!known && server.tries < SERVER_GUESTS) {
        server.asked_as[server.tries] = nonce;
        server.asked_at[server.tries++] = from;
    }
    s_put64(answer + 1, nonce);
    if (server.forges == FORGE_STRANGER) s_no(&stranger, nonce + 1, S_NO_ROOM, 0);
    if (server.forges == FORGE_NO) s_no(&stranger, nonce, S_NO_ROOM, 0);
    if (server.forges == FORGE_GO) {
        uint8_t go[9] = {S_GO};
        s_put64(go + 1, nonce), s_openly(&stranger, go, sizeof go);
    }
    if (server.lose_asks > 0) {
        server.lose_asks--;
        return;
    }
    if (s_get64(body + 10) != cookie) {
        s_put64(answer + 9, cookie);
        s_openly(&stranger, answer, 17);
        return;
    }
    if (g && g->nonce == nonce && g->service == service) {
        answer[0] = S_GO, s_openly(g, answer, 9);
        return;
    }
    if (server.denied == nonce || server.busy > 0) {
        if (server.denied != nonce) server.busy--, server.denied = nonce;
        s_no(&stranger, nonce, server.reason, 0);
        return;
    }
    if (service == S_JOIN && !server.scripted &&
        (!server.open || server.hub.ended || memcmp(body + 18, server.name, 16))) {
        s_no(&stranger, nonce, S_NO_ROOM, 0);
        return;
    }
    if (!g) {
        g = &server.guest[0];       // a free place, or that of the one not heard for the longest time
        for (int i = 0; i < SERVER_GUESTS; i++)
            if (server.guest[i].heard < g->heard) g = &server.guest[i];
    }
    coop_link_close(g->link);
    *g = (Guest){.address = from, .nonce = nonce, .service = service, .heard = now, .since = now};
    CoopLinkConfig c = {.self = 1, .peer = 2, .creator = 1, .generation = (uint16_t)service,
                        .secret = service == S_CREATE ? server_open_secret : server.secret, .secret_size = 32,
                        .send = s_openly, .random = plat_random, .context = g};
    g->link = coop_link_open(&c, now);
    server.went++;
    answer[0] = S_GO, s_openly(g, answer, 9);
    if (server.forges == FORGE_ALERT) s_openly(g, s_alert, sizeof s_alert);
    if (server.breaks > 0) {
        static const uint8_t none[25] = {22, 254, 253, 0, 0, 0, 0, 0, 0, 0, 9, 0, 12, 2};
        server.breaks--, s_openly(g, none, sizeof none);
    }
}

static void s_own(uint64_t from, const uint8_t *body, size_t size, uint64_t now) {
    uint8_t in[COOP_LINK_MESSAGE];
    CoopWireHeader h;
    const uint8_t *said;
    size_t said_size;
    if (size == 34 && body[0] == S_ASK) {
        s_ask(from, body, now);
        return;
    }
    Guest *g = guest_at(from);
    if (!g || !g->link || !size || body[0] < 20 || g == server.cut || now - g->since < server.slow_ms) return;
    g->heard = now;
    if (server.refuse > 0 && coop_link_state(g->link) == COOP_LINK_CONNECTING) {
        server.refuse--, s_openly(g, s_alert, sizeof s_alert);
        coop_link_close(g->link), g->link = NULL;
        return;
    }
    size_t n = coop_link_receive(g->link, body, size, now, in);
    if (!g->ready && g->service != S_CREATE && coop_link_state(g->link) == COOP_LINK_UP) g->ready = now;
    if (!n || !coop_wire_get(in, n, &h, &said, &said_size) || !said_size) return;
    if (h.kind == COOP_WIRE_CONTROL) {
        if (said[0] == COOP_HUB_HELLO && said_size == COOP_HUB_HELLO_SIZE) {
            g->hello = s_get64(said + COOP_HUB_HELLO_NONCE);
            if (!g->waited) g->waited = now - g->ready + 1;
        }
        if (server.open && !server.scripted) coop_hub_receive(&server.hub, from, in, n, now);
    } else if (said[0] == S_OPEN && said_size == 60 && g->service == S_CREATE) {
        s_open(g, said, now);
    } else if (said[0] == S_SEAT && said_size == 6 && server.open && from == server.hub.config.creator_address) {
        unsigned peer = said[1], yes = said[5];
        if (peer < 1 || peer > COOP_MAX_PEERS || server.hub.seat[peer - 1].seating != said[2] ||
            (said[3] | said[4] << 8) != server.hub.config.generation)
            return;
        server.seats[yes != 0]++;
        if (server.lose_seat > 0) server.lose_seat--;
        else if (yes) coop_hub_seat(&server.hub, peer, now);
        else coop_hub_refuse(&server.hub, peer, now);
    }
}

// Whether a lying server keeps this one to itself.
static int s_swallows(const CoopWireHeader *h) {
    return server.seats_anyone && h->kind == COOP_WIRE_LINK && (h->src == 1 || h->dst == 1);
}

static void server_pump(void) {
    uint8_t in[COOP_WIRE_HEADER + COOP_LINK_DATAGRAM];
    uint64_t from, now = plat_now_ms();
    CoopWireHeader h;
    const uint8_t *body;
    size_t size;
    for (int n; server.socket && (n = plat_udp_recv(server.socket, &from, in, sizeof in, 0)) > 0;) {
        if (server.silent || n > (int)sizeof in || !coop_wire_get(in, (size_t)n, &h, &body, &size)) continue;
        now = plat_now_ms();
        if (h.kind == COOP_WIRE_LINK && !h.src && !h.dst) {
            s_own(from, body, size, now);
        } else if (h.kind == COOP_WIRE_CONTROL) {
            server.openly++;        // a game never says these openly
        } else if (server.poses_as && h.dst == server.poses_as) {
            if (h.kind == COOP_WIRE_LINK) server.posed(body, size, now);
        } else if (server.scripted) {
            for (int i = 0; i < SERVER_GUESTS; i++)
                if (server.guest[i].self && server.guest[i].self == h.dst)
                    plat_udp_send(server.socket, server.guest[i].address, in, (size_t)n);
        } else if (server.open && !s_swallows(&h)) {
            coop_hub_receive(&server.hub, from, in, (size_t)n, now);
        }
    }
    if (!server.socket || server.silent) return;
    if (server.open) coop_hub_tick(&server.hub, now);
    for (unsigned k = 0; server.open && server.seats_anyone && k < COOP_MAX_PEERS; k++)
        if (server.hub.seat[k].state == COOP_HUB_SEAT_PROVISIONAL) coop_hub_seat(&server.hub, k + 1, now);
    for (int i = 0; i < SERVER_GUESTS; i++)
        if (server.guest[i].link) coop_link_tick(server.guest[i].link, now);
}

static void server_close(void) {
    for (int i = 0; i < SERVER_GUESTS; i++) coop_link_close(server.guest[i].link);
    plat_udp_close(server.socket);
    memset(&server, 0, sizeof server);
}

// Forgets everything and listens at `ip4` (0: every network). The port, or 0.
static unsigned server_open(uint32_t ip4, uint32_t loss_ms) {
    server_close();
    server.loss_ms = loss_ms;
    memcpy(server.name, server_name, 16), memcpy(server.secret, server_room_secret, 32);
    server.socket = plat_udp_open(ip4, 0, 3 * 0x200 * 2 * 1200);
    return server.socket ? plat_udp_port(server.socket) : 0;
}

#endif
