// The co-op transport on the loopback backend (runtime/coop_transport.c, docs/sim-online/transport.md): real sockets
// on 127.0.0.1 and real threads, four games in one process. tests/coop_transport_test.py builds and runs it with the
// platform file of the system it runs on.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "coop_transport.h"
#include "platform/platform.h"

#ifndef _WIN32
#include <stdbool.h>
// the one SDL call linux.c makes
bool SDL_SetClipboardText(const char *text) { (void)text; return true; }
#endif

// the rest of the game's one call into the platform file's exit path
void rt_mods_shutdown(void) {}

static int failures, checks;
#define CHECK(cond, ...)                                                                                              \
    do {                                                                                                              \
        checks++;                                                                                                     \
        if (!(cond)) {                                                                                                \
            failures++;                                                                                               \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                               \
            printf(__VA_ARGS__);                                                                                      \
            printf("\n");                                                                                             \
        }                                                                                                             \
    } while (0)

enum { GAMES = 4, LOG = 8192, WAIT = 15000 };

typedef struct {
    uint8_t type, peer, creator, reason, kind, to_all;
    uint32_t size, sum;
} Seen;

typedef struct {
    CoopTp *tp;
    Seen log[LOG];
    int n;
} Game;

// A message's bytes are a function of its tag and its size, so a receiver checks every byte. The tag is in the first
// two bytes (a one-byte message has tags below 256).
static uint8_t byte_of(uint32_t tag, uint32_t i) {
    return i == 0 ? (uint8_t)tag : i == 1 ? (uint8_t)(tag >> 8) : (uint8_t)(tag * 31u + i * 7u + (i >> 8));
}

static uint8_t scratch[COOP_WIRE_MESSAGE_MAX + 1];

static const uint8_t *message(uint32_t tag, size_t size) {
    for (size_t i = 0; i < size; i++) scratch[i] = byte_of(tag, (uint32_t)i);
    return scratch;
}

// The tag a message was made with, or 0xffffffff when a byte of it is not what that tag gives.
static uint32_t tag_of(const uint8_t *bytes, size_t size) {
    uint32_t tag = (size > 0 ? bytes[0] : 0) | (size > 1 ? bytes[1] << 8 : 0);
    for (size_t i = 0; i < size; i++)
        if (bytes[i] != byte_of(tag, (uint32_t)i)) return 0xffffffffu;
    return tag;
}

static void seen(void *context, const CoopTpEvent *e) {
    Game *g = context;
    if (g->n == LOG) return;
    Seen *s = &g->log[g->n++];
    *s = (Seen){e->type, e->peer, e->creator, e->reason, e->kind, e->to_all, (uint32_t)e->size, 0};
    if (e->type == COOP_TP_MESSAGE) s->sum = tag_of(e->bytes, e->size);
}

static void poll(Game *g) {
    if (g->tp) coop_tp_poll(g->tp, seen, g);
}

static int count(const Game *g, unsigned type, unsigned peer) {
    int n = 0;
    for (int i = 0; i < g->n; i++) n += g->log[i].type == type && (!peer || g->log[i].peer == peer);
    return n;
}

static const Seen *last(const Game *g, unsigned type) {
    for (int i = g->n - 1; i >= 0; i--)
        if (g->log[i].type == type) return &g->log[i];
    return NULL;
}

// Messages with this tag that g has seen.
static int tagged(const Game *g, uint32_t tag) {
    int n = 0;
    for (int i = 0; i < g->n; i++) n += g->log[i].type == COOP_TP_MESSAGE && g->log[i].sum == tag;
    return n;
}

// Polls every game until done() says so. 0 when it never did.
static Game games[GAMES + 2];
static void fake_pump(void);
static int until(int (*done)(void)) {
    uint64_t t0 = plat_now_ms();
    for (;;) {
        fake_pump();
        for (int i = 0; i < GAMES + 2; i++) poll(&games[i]);
        if (done()) return 1;
        if (plat_now_ms() - t0 > WAIT) return 0;
        plat_sleep_ms(2);
    }
}

static void quiet(uint32_t ms) {
    uint64_t t0 = plat_now_ms();
    while (plat_now_ms() - t0 < ms) {
        fake_pump();
        for (int i = 0; i < GAMES + 2; i++) poll(&games[i]);
        plat_sleep_ms(2);
    }
}

static unsigned port;
static CoopTp *join_room(void) {
    return coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .port = (uint16_t)port, .alive_ms = 100,
                                        .loss_ms = 1500});
}

static int all_joined(void) {
    for (int i = 0; i < GAMES; i++)
        if (coop_tp_roster(games[i].tp) != 0xf) return 0;
    return 1;
}

static uint32_t want_tag;
static int want_game, want_count;
static int got_tag(void) { return tagged(&games[want_game], want_tag) >= want_count; }
static int wait_tag(int game, uint32_t tag, int n) {
    want_game = game, want_tag = tag, want_count = n;
    return until(got_tag);
}

static unsigned want_type, want_peer;
static int got_event(void) { return count(&games[want_game], want_type, want_peer) >= want_count; }
static int wait_event(int game, unsigned type, unsigned peer, int n) {
    want_game = game, want_type = type, want_peer = peer, want_count = n;
    return until(got_event);
}

// ---- a member that is no transport: a bare socket, to say what a transport never says

typedef struct {
    PlatUdp *socket;
    unsigned self;
    uint16_t generation;
    uint64_t token;
} Bare;

static void put64(uint8_t *p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static uint64_t get64(const uint8_t *p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)p[i] << (8 * i);
    return v;
}

static void bare_send(Bare *b, CoopWireHeader h, const uint8_t *body, size_t size) {
    static uint8_t out[COOP_WIRE_HEADER + COOP_WIRE_MESSAGE_MAX];
    h.version = COOP_WIRE_VERSION;
    if (!h.parts) h.parts = 1;
    coop_wire_put(&h, out);
    memcpy(out + COOP_WIRE_HEADER, body, size);
    plat_udp_send(b->socket, plat_udp_address(PLAT_UDP_LOCALHOST, (uint16_t)port), out, COOP_WIRE_HEADER + size);
}

static int bare_join(Bare *b) {
    uint8_t hello[COOP_HUB_HELLO_SIZE] = {COOP_HUB_HELLO}, in[256];
    uint64_t from, t0 = plat_now_ms();
    b->socket = plat_udp_open(PLAT_UDP_LOCALHOST, 0, 0);
    if (!b->socket) return 0;
    put64(hello + COOP_HUB_HELLO_NONCE, 0x1234567890abcdefull);
    while (plat_now_ms() - t0 < WAIT) {
        bare_send(b, (CoopWireHeader){.kind = COOP_WIRE_CONTROL}, hello, sizeof hello);
        int n = plat_udp_recv(b->socket, &from, in, sizeof in, 100);
        CoopWireHeader h;
        const uint8_t *body;
        size_t size;
        if (n > 0 && coop_wire_get(in, (size_t)n, &h, &body, &size) && h.kind == COOP_WIRE_CONTROL &&
            size == COOP_HUB_WELCOME_SIZE && body[0] == COOP_HUB_WELCOME) {
            b->self = body[COOP_HUB_WELCOME_PEER], b->generation = h.generation;
            b->token = get64(body + COOP_HUB_WELCOME_TOKEN);
            return 1;
        }
    }
    return 0;
}

static void bare_alive(Bare *b) {
    uint8_t alive[COOP_HUB_ALIVE_SIZE] = {COOP_HUB_ALIVE};
    put64(alive + 1, b->token);
    bare_send(b, (CoopWireHeader){.kind = COOP_WIRE_CONTROL, .src = (uint8_t)b->self, .generation = b->generation},
              alive, sizeof alive);
}

// ---- a hub that is no hub: a bare socket the joiner's `port` points at. It says what a hub never says, falls
// silent, answers CHALLENGE and skips a notice, so that the transport's own checks are tested and not the hub's.

enum { FAKE_SILENT, FAKE_ANSWERS, FAKE_JUNK, FAKE_NOT_MEMBER, FAKE_CHALLENGES };

static struct {
    PlatUdp *socket;
    unsigned port;
    int mode;                   // what it does with a HELLO or an ALIVE: FAKE_ ..
    uint16_t generation;
    uint64_t member;            // where the last HELLO came from
    uint64_t nonce, cookie;     // of the last HELLO
    uint8_t roster, seatings[COOP_MAX_PEERS];   // what FAKE_ANSWERS answers an ALIVE with
    unsigned self;              // the peer id it gave
    uint32_t sequence;
    int hellos, alives, ends;
} fake;

static void fake_send(CoopWireHeader h, const uint8_t *body, size_t size) {
    static uint8_t out[COOP_WIRE_HEADER + COOP_WIRE_MESSAGE_MAX];
    h.version = COOP_WIRE_VERSION;
    if (!h.parts) h.parts = 1;
    coop_wire_put(&h, out);
    memcpy(out + COOP_WIRE_HEADER, body, size);
    plat_udp_send(fake.socket, fake.member, out, COOP_WIRE_HEADER + size);
}

static void fake_say(unsigned dst, uint16_t generation, const uint8_t *body, size_t size) {
    fake_send((CoopWireHeader){.kind = COOP_WIRE_CONTROL, .dst = (uint8_t)dst, .generation = generation,
                               .sequence = fake.sequence++}, body, size);
}

static void fake_challenge(uint64_t cookie) {
    uint8_t body[COOP_HUB_CHALLENGE_SIZE] = {COOP_HUB_CHALLENGE};
    put64(body + COOP_HUB_CHALLENGE_NONCE, fake.nonce);
    put64(body + COOP_HUB_CHALLENGE_COOKIE, cookie);
    fake_say(0, fake.generation, body, sizeof body);
}

static void fake_welcome(unsigned peer, unsigned creator, unsigned roster) {
    uint8_t body[COOP_HUB_WELCOME_SIZE] = {COOP_HUB_WELCOME, (uint8_t)peer, (uint8_t)creator, 4, (uint8_t)roster};
    put64(body + COOP_HUB_WELCOME_TOKEN, 0x7071727374757677ull);
    put64(body + COOP_HUB_WELCOME_NONCE, fake.nonce);
    memcpy(body + COOP_HUB_WELCOME_SEATINGS, fake.seatings, COOP_MAX_PEERS);
    fake_say(peer, fake.generation, body, sizeof body);
}

static void fake_alive(uint16_t generation) {
    uint8_t body[COOP_HUB_ALIVE_ANSWER_SIZE] = {COOP_HUB_ALIVE, 1, fake.roster, 0};
    memcpy(body + COOP_HUB_ALIVE_SEATINGS, fake.seatings, COOP_MAX_PEERS);
    fake_say(fake.self, generation, body, sizeof body);
}

static void fake_end(unsigned dst, uint16_t generation, unsigned reason) {
    fake_say(dst, generation, (uint8_t[]){COOP_HUB_END, (uint8_t)reason}, COOP_HUB_ENDED_SIZE);
}

// Reads what the joiner said, without waiting, and answers as the mode has it.
static void fake_pump(void) {
    uint8_t in[COOP_TP_DATAGRAM];
    uint64_t from;
    CoopWireHeader h;
    const uint8_t *body;
    size_t size;
    for (int n; fake.socket && (n = plat_udp_recv(fake.socket, &from, in, sizeof in, 0)) > 0;) {
        if (!coop_wire_get(in, (size_t)n, &h, &body, &size) || h.kind != COOP_WIRE_CONTROL || !size) continue;
        if (body[0] == COOP_HUB_HELLO && size == COOP_HUB_HELLO_SIZE) {
            fake.member = from, fake.hellos++;
            fake.nonce = get64(body + COOP_HUB_HELLO_NONCE), fake.cookie = get64(body + COOP_HUB_HELLO_COOKIE);
            if (fake.mode == FAKE_CHALLENGES) fake_challenge(fake.cookie + 1);
        } else if (body[0] == COOP_HUB_ALIVE && size == COOP_HUB_ALIVE_SIZE) {
            fake.alives++;
            if (fake.mode == FAKE_ANSWERS) fake_alive(fake.generation);
            if (fake.mode == FAKE_NOT_MEMBER) fake_end(0, (uint16_t)(fake.generation + 1), COOP_HUB_NOT_MEMBER);
            if (fake.mode == FAKE_JUNK) {
                // everything a transport must not take for a word of its hub: the answer in another generation and
                // to another peer, a forwarded datagram of another generation, an END for another member, bytes
                // that are no datagram
                fake_alive((uint16_t)(fake.generation + 1));
                fake_say(fake.self == 1 ? 2 : 1, fake.generation,
                         (uint8_t[]){COOP_HUB_ALIVE, 1, fake.roster, 0, 1, 1, 1, 1}, COOP_HUB_ALIVE_ANSWER_SIZE);
                fake_send((CoopWireHeader){.kind = COOP_WIRE_STATE, .src = 1, .dst = (uint8_t)fake.self,
                                           .generation = (uint16_t)(fake.generation + 1)}, message(4900, 32), 32);
                fake_end(fake.self == 1 ? 2 : 1, fake.generation, COOP_HUB_CLOSED);
                fake_end(fake.self, (uint16_t)(fake.generation + 1), COOP_HUB_CLOSED);
                plat_udp_send(fake.socket, fake.member, "no datagram", 11);
            }
        } else if (body[0] == COOP_HUB_END && size == COOP_HUB_END_SIZE) {
            fake.ends++;
        }
    }
}

static int fake_heard_hello(void) { return fake.hellos > 0; }
static int fake_heard_end(void) { return fake.ends > 0; }

// A game joins at the fake hub and is welcomed as peer 2 of a room whose creator is peer 1.
static int fake_join(int game, uint32_t loss_ms) {
    fake.hellos = fake.alives = fake.ends = 0, fake.mode = FAKE_ANSWERS, fake.self = 2;
    fake.roster = 3, memcpy(fake.seatings, (uint8_t[]){1, 1, 0, 0}, COOP_MAX_PEERS);
    games[game].n = 0;
    games[game].tp = coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .port = (uint16_t)fake.port,
                                                  .alive_ms = 100, .loss_ms = loss_ms});
    if (!games[game].tp || !until(fake_heard_hello)) return 0;
    fake_welcome(2, 1, 3);
    return wait_event(game, COOP_TP_PEER_JOINED, 1, 1);
}

static void fake_leave(int game) {
    coop_tp_close(games[game].tp);
    games[game].tp = NULL, games[game].n = 0;
    quiet(20);                  // its END, if it said one, is read and forgotten
}

static void test_fake_hub(void) {
    fake.socket = plat_udp_open(PLAT_UDP_LOCALHOST, 0, COOP_TP_SOCKET_BUFFER);
    CHECK(fake.socket, "the fake hub's socket opened");
    if (!fake.socket) return;
    fake.port = plat_udp_port(fake.socket), fake.generation = 0x4242;
    Game *g = &games[0];

    // CHALLENGE: the cookie comes back in the next HELLO.
    fake.mode = FAKE_SILENT, fake.hellos = 0;
    g->tp = coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .port = (uint16_t)fake.port, .alive_ms = 100,
                                         .loss_ms = 1500});
    CHECK(g->tp && until(fake_heard_hello), "a joiner says HELLO to the fake hub");
    if (!g->tp) return;
    fake_challenge(0xc00c1e5ull);
    fake.hellos = 0;
    CHECK(until(fake_heard_hello) && fake.cookie == 0xc00c1e5ull, "CHALLENGE: the next HELLO carries the cookie");

    // A WELCOME whose creator or own seat the roster does not have is not taken.
    memcpy(fake.seatings, (uint8_t[]){1, 1, 0, 0}, COOP_MAX_PEERS);
    fake_welcome(2, 0, 3), fake_welcome(2, 5, 3), fake_welcome(2, 3, 3), fake_welcome(2, 1, 1), fake_welcome(5, 1, 3);
    quiet(100);
    CHECK(!g->n && !coop_tp_self(g->tp), "a WELCOME with a creator or a seat that is none is not taken");
    fake.self = 2, fake.roster = 3, fake.mode = FAKE_ANSWERS;
    fake_welcome(2, 1, 3);
    CHECK(wait_event(0, COOP_TP_PEER_JOINED, 1, 1) && g->log[0].type == COOP_TP_JOINED && coop_tp_self(g->tp) == 2 &&
              coop_tp_creator(g->tp) == 1 && coop_tp_generation(g->tp) == 0x4242, "a good one is");

    // The ALIVE answer makes up for a notice that was never sent: a member that appeared, one that went (reason 0),
    // a seat whose seating number changed.
    fake.roster = 7, fake.seatings[2] = 1;
    CHECK(wait_event(0, COOP_TP_PEER_JOINED, 3, 1), "the ALIVE answer shows a member whose PEER_JOINED was lost");
    fake.roster = 3;
    CHECK(wait_event(0, COOP_TP_PEER_LEFT, 3, 1) && !last(g, COOP_TP_PEER_LEFT)->reason,
          "and one whose PEER_LEFT was lost, with no reason");
    fake.roster = 7, fake.seatings[2] = 2;
    CHECK(wait_event(0, COOP_TP_PEER_JOINED, 3, 2), "the seat is taken again");
    fake.seatings[2] = 3;
    CHECK(wait_event(0, COOP_TP_PEER_JOINED, 3, 3) && count(g, COOP_TP_PEER_LEFT, 3) == 2,
          "another seating number in a seat is PEER_LEFT then PEER_JOINED");

    // The transport's own receive filter. The fake hub forwards what a real hub would have dropped: another
    // generation, this game as the sender, a sender that is no member or no seat, another destination, a CARRIER
    // to all. Then a good datagram to this game and a good STATE to all.
    CoopWireHeader good = {.kind = COOP_WIRE_CARRIER, .src = 1, .dst = 2, .generation = fake.generation};
    CoopWireHeader h = good;
    int before = count(g, COOP_TP_MESSAGE, 0);
    h.generation++, fake_send(h, message(4000, 64), 64);
    h = good, h.src = 2, fake_send(h, message(4001, 64), 64);
    h = good, h.src = 4, fake_send(h, message(4002, 64), 64);
    h = good, h.src = 0, fake_send(h, message(4003, 64), 64);
    h = good, h.dst = 3, fake_send(h, message(4004, 64), 64);
    h = good, h.dst = 0, fake_send(h, message(4005, 64), 64);
    fake_send(good, message(4006, 64), 64);
    h = good, h.kind = COOP_WIRE_STATE, h.dst = 0, fake_send(h, message(4007, 64), 64);
    CHECK(wait_tag(0, 4006, 1) && wait_tag(0, 4007, 1), "the transport takes a good datagram and a STATE to all");
    quiet(100);
    CHECK(count(g, COOP_TP_MESSAGE, 0) == before + 2, "and none of the six a hub would have dropped");

    // A member whose hub answers stays, for twice the loss time. Then the hub's address goes on sending, but
    // nothing this game takes: after loss_ms the room has ended, as with a hub that is silent.
    quiet(3000);
    CHECK(!count(g, COOP_TP_ENDED, 0) && fake.alives > 20, "a member whose hub answers stays");
    fake.mode = FAKE_JUNK;
    uint64_t t0 = plat_now_ms();
    CHECK(wait_event(0, COOP_TP_ENDED, 0, 1) && last(g, COOP_TP_ENDED)->reason == COOP_TP_NO_ANSWER,
          "a member that hears only what it does not take ends with: no answer");
    CHECK(plat_now_ms() - t0 >= 1300 && plat_now_ms() - t0 < 4000, "after loss_ms (%u ms)",
          (unsigned)(plat_now_ms() - t0));
    CHECK(g->log[g->n - 1].type == COOP_TP_ENDED && !tagged(g, 4900), "and ENDED is the last event");
    fake_leave(0);

    // END. For another member or in another generation it is not this game's; to dst 0 it is "you hold no seat
    // here" from whatever hub has the port now, and ends the room at once.
    CHECK(fake_join(0, 1500), "a second joiner is welcomed");
    fake_end(1, fake.generation, COOP_HUB_CLOSED);
    fake_end(2, (uint16_t)(fake.generation + 1), COOP_HUB_CLOSED);
    quiet(200);
    CHECK(!count(g, COOP_TP_ENDED, 0), "an END for another member, or in another generation, is not taken");
    fake.mode = FAKE_NOT_MEMBER;
    t0 = plat_now_ms();
    CHECK(wait_event(0, COOP_TP_ENDED, 0, 1) && last(g, COOP_TP_ENDED)->reason == COOP_HUB_NOT_MEMBER,
          "END to dst 0 in another generation ends the room: not a member");
    CHECK(plat_now_ms() - t0 < 1000, "at once, not after loss_ms");
    fake_leave(0);

    // A join that is answered CHALLENGE every time, and never a seat, ends after loss_ms all the same.
    fake.mode = FAKE_CHALLENGES, fake.hellos = 0;
    t0 = plat_now_ms();
    g->tp = coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .port = (uint16_t)fake.port, .alive_ms = 100,
                                         .loss_ms = 600});
    CHECK(wait_event(0, COOP_TP_ENDED, 0, 1) && last(g, COOP_TP_ENDED)->reason == COOP_TP_NO_ANSWER && g->n == 1,
          "a join that only ever gets CHALLENGE ends: no answer, the only event");
    CHECK(plat_now_ms() - t0 >= 600 && fake.hellos > 2, "after loss_ms, having answered the challenges");
    fake_leave(0);

    // A queue of nothing but room events: the game does not poll while a seat changes hands more often than the
    // queue has entries. The event that cannot be kept ends the room for this game; the hub is told; the game gets
    // a queue of events and then ENDED.
    CHECK(fake_join(0, 1500), "a third joiner is welcomed");
    CoopTp *sleeper = g->tp;
    g->tp = NULL, g->n = 0;
    for (unsigned i = 0; i < COOP_TP_QUEUE / 2 + 32; i++) {
        uint8_t seating = (uint8_t)(1 + i % 200);
        fake_say(2, fake.generation, (uint8_t[]){COOP_HUB_PEER_JOINED, 3, 7, 1, seating}, COOP_HUB_PEER_JOINED_SIZE);
        fake_say(2, fake.generation, (uint8_t[]){COOP_HUB_PEER_LEFT, 3, COOP_HUB_LEFT, 3, seating},
                 COOP_HUB_PEER_LEFT_SIZE);
        if (i % 32 == 31) quiet(1);
    }
    CHECK(until(fake_heard_end), "a transport that cannot keep a room event tells the hub END");
    g->tp = sleeper;
    CHECK(wait_event(0, COOP_TP_ENDED, 0, 1) && last(g, COOP_TP_ENDED)->reason == COOP_TP_OVERRUN,
          "and the game hears the end: overrun");
    CHECK(g->n == COOP_TP_QUEUE + 1 && g->log[g->n - 1].type == COOP_TP_ENDED,
          "after a queue of room events (%d), ENDED last", g->n - 1);
    CHECK(!coop_tp_send(g->tp, 1, COOP_WIRE_STATE, "x", 1), "and sends nothing more");
    fake_leave(0);

    // The case the dst 0 rule is for. A room's creator is gone without a word (the fake hub's socket closes) and
    // the next room opens on the same port in another generation. The member of the old room goes on saying ALIVE;
    // the new hub answers "not a member", and the old room ends for it at once.
    CHECK(fake_join(0, 600), "a fourth joiner is welcomed");
    plat_udp_close(fake.socket);
    fake.socket = NULL;
    games[1].tp = coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .create = 1, .capacity = 2,
                                               .port = (uint16_t)fake.port, .generation_set = 1,
                                               .generation = 0x4243, .alive_ms = 100, .loss_ms = 600});
    CHECK(games[1].tp, "the next room opens on the dead room's port");
    CHECK(wait_event(0, COOP_TP_ENDED, 0, 1) && last(g, COOP_TP_ENDED)->reason == COOP_HUB_NOT_MEMBER,
          "the old room's member is told by the new hub: not a member");
    CHECK(wait_event(1, COOP_TP_JOINED, 0, 1) && !count(&games[1], COOP_TP_PEER_JOINED, 0),
          "and the new room never had it");
    fake_leave(0);
    coop_tp_close(games[1].tp);
    games[1].tp = NULL, games[1].n = 0;
}

// ---- the tests

static void test_room(void) {
    // Four games: the first creates the room on a port the OS picks, three join it.
    games[0].tp = coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .create = 1, .capacity = 4,
                                               .alive_ms = 100, .loss_ms = 1500, .hold_ms = 300});
    CHECK(games[0].tp, "the creator's transport opened");
    if (!games[0].tp) return;
    port = coop_tp_port(games[0].tp);
    CHECK(port, "the hub has a port");
    CHECK(!coop_tp_self(games[0].tp) && !coop_tp_send(games[0].tp, 2, COOP_WIRE_CARRIER, "x", 1),
          "nothing is sent before JOINED was polled");
    for (int i = 1; i < GAMES; i++) CHECK((games[i].tp = join_room()), "game %d opened", i);
    CHECK(until(all_joined), "every game heard of every other");
    unsigned ids = 0;
    for (int i = 0; i < GAMES; i++) {
        Game *g = &games[i];
        ids |= 1u << coop_tp_self(g->tp);
        CHECK(g->log[0].type == COOP_TP_JOINED && count(g, COOP_TP_JOINED, 0) == 1, "game %d: JOINED first, once", i);
        CHECK(coop_tp_creator(g->tp) == 1 && g->log[0].creator == 1, "game %d knows the creator", i);
        CHECK(count(g, COOP_TP_PEER_JOINED, 0) == 3 && !count(g, COOP_TP_PEER_JOINED, coop_tp_self(g->tp)),
              "game %d: each other member joined once", i);
        CHECK(coop_tp_generation(g->tp) == coop_tp_generation(games[0].tp), "game %d has the room's generation", i);
    }
    CHECK(coop_tp_self(games[0].tp) == 1 && ids == 0x1e, "the creator is peer 1 and the ids are 1 to 4");

    // A fifth game finds the room full.
    games[4].tp = join_room();
    CHECK(wait_event(4, COOP_TP_ENDED, 0, 1) && last(&games[4], COOP_TP_ENDED)->reason == COOP_TP_FULL,
          "a fifth game is told the room is full");
    CHECK(!count(&games[4], COOP_TP_JOINED, 0), "and never joined");
    coop_tp_close(games[4].tp);
    games[4].tp = NULL, games[4].n = 0;
}

// The game whose peer id is `peer`.
static int game_of(unsigned peer) {
    for (int i = 0; i < GAMES + 2; i++)
        if (games[i].tp && coop_tp_self(games[i].tp) == peer) return i;
    return -1;
}

static void test_messages(void) {
    // Every size class from every member to every other: one byte, the longest that fits one datagram, the first
    // that is split, the game's packet capacity, the longest message.
    static const size_t sizes[] = {1, COOP_TP_DATAGRAM - COOP_WIRE_HEADER, COOP_TP_DATAGRAM - COOP_WIRE_HEADER + 1,
                                   COOP_TP_PACKET, COOP_WIRE_MESSAGE_MAX};
    uint32_t tag = 1;
    for (unsigned from = 1; from <= 4; from++)
        for (unsigned to = 1; to <= 4; to++)
            for (unsigned s = 0; s < 5 && from != to; s++, tag++) {
                unsigned kind = s & 1 ? COOP_WIRE_CARRIER : COOP_WIRE_LINK;
                CHECK(coop_tp_send(games[game_of(from)].tp, to, kind, message(tag, sizes[s]), sizes[s]),
                      "%u -> %u, %zu bytes: sent", from, to, sizes[s]);
                CHECK(wait_tag(game_of(to), tag, 1), "%u -> %u, %zu bytes: arrived whole", from, to, sizes[s]);
                const Seen *m = last(&games[game_of(to)], COOP_TP_MESSAGE);
                CHECK(m->peer == from && m->kind == kind && m->size == sizes[s] && !m->to_all,
                      "%u -> %u: sender, kind and size as sent", from, to);
            }
    quiet(50);
    for (int i = 0; i < GAMES; i++)
        CHECK(count(&games[i], COOP_TP_MESSAGE, 0) == 15, "game %d got 15 messages, each once", i);

    // To all: STATE reaches each other member once and not its sender; anything else is refused at the sender.
    CHECK(coop_tp_send(games[1].tp, 0, COOP_WIRE_STATE, message(900, 700), 700), "STATE to all: sent");
    CHECK(!coop_tp_send(games[1].tp, 0, COOP_WIRE_CARRIER, message(901, 700), 700), "CARRIER to all is refused");
    CHECK(!coop_tp_send(games[1].tp, 0, COOP_WIRE_LINK, message(901, 700), 700), "LINK to all is refused");
    for (int i = 0; i < GAMES; i++)
        if (i != 1) {
            CHECK(wait_tag(i, 900, 1), "STATE to all reached game %d", i);
            CHECK(last(&games[i], COOP_TP_MESSAGE)->to_all == 1, "and is marked as sent to all");
        }
    quiet(50);
    for (int i = 0; i < GAMES; i++) CHECK(tagged(&games[i], 900) == (i != 1), "once, and not its sender (game %d)", i);

    // "To all" counts on its own: a split message to all and a split message to one member, sent in turns, both join.
    unsigned a = coop_tp_self(games[2].tp), b = coop_tp_self(games[3].tp);
    for (int i = 0; i < 8; i++) {
        CHECK(coop_tp_send(games[2].tp, 0, COOP_WIRE_STATE, message(910 + i, 3000), 3000), "to all, split");
        CHECK(coop_tp_send(games[2].tp, b, COOP_WIRE_STATE, message(920 + i, 3000), 3000), "to one, split");
    }
    for (int i = 0; i < 8; i++) CHECK(wait_tag(3, 910 + i, 1) && wait_tag(3, 920 + i, 1), "both kinds joined (%d)", i);
    (void)a;

    // What a transport refuses to send.
    CoopTp *tp = games[1].tp;
    CHECK(!coop_tp_send(tp, coop_tp_self(tp), COOP_WIRE_CARRIER, "x", 1), "nothing to itself");
    CHECK(!coop_tp_send(tp, 5, COOP_WIRE_CARRIER, "x", 1) && !coop_tp_send(tp, 200, COOP_WIRE_STATE, "x", 1),
          "nothing to an id that is no seat");
    CHECK(!coop_tp_send(tp, 1, COOP_WIRE_CONTROL, "x", 1) && !coop_tp_send(tp, 1, 9, "x", 1), "only the three kinds");
    CHECK(!coop_tp_send(tp, 1, COOP_WIRE_CARRIER, message(1, COOP_WIRE_MESSAGE_MAX + 1), COOP_WIRE_MESSAGE_MAX + 1),
          "nothing longer than the longest message");
    CHECK(coop_tp_send(tp, 1, COOP_WIRE_STATE, NULL, 0) && wait_tag(0, 0, 1), "an empty message is a message");
}

static void test_budget(void) {
    CoopTp *tp = games[1].tp;
    unsigned self = coop_tp_self(tp), to = self == 2 ? 3 : 2, other = self == 4 ? 3 : 4;
    quiet(20);
    CHECK(coop_tp_budget(tp, to) == COOP_TP_BUDGET, "a full budget after a poll");
    CHECK(!coop_tp_budget(tp, self) && !coop_tp_budget(tp, 0) && !coop_tp_budget(tp, 5), "none for what is no member");
    for (int i = 0; i < 5; i++) coop_tp_send(tp, to, COOP_WIRE_CARRIER, message(1000, 1400), 1400);
    coop_tp_send(tp, to, COOP_WIRE_STATE, message(1001, 100), 100);
    CHECK(coop_tp_budget(tp, to) == COOP_TP_BUDGET - 5,
          "each of the game's packets takes one, split or not; STATE none");
    CHECK(coop_tp_budget(tp, other) == COOP_TP_BUDGET, "counted per destination");
    for (int i = 0; i < COOP_TP_BUDGET + 3; i++) coop_tp_send(tp, to, COOP_WIRE_CARRIER, "x", 1);
    CHECK(coop_tp_budget(tp, to) == 0, "it ends at 0");
    coop_tp_poll(tp, seen, &games[1]);
    CHECK(coop_tp_budget(tp, to) == COOP_TP_BUDGET, "the next pass begins with the poll");
    CHECK(wait_tag(game_of(to), 1001, 1), "the pass arrived");
    quiet(100);

    // A whole budget of full packets to one member in one pass: 0x200 packets, 1,024 datagrams, through the hub. The
    // sockets' buffers and the queue are sized for it (COOP_TP_SOCKET_BUFFER, COOP_TP_QUEUE).
    coop_tp_poll(tp, seen, &games[1]);
    int took = 0;
    for (int i = 0; i < COOP_TP_BUDGET; i++) took += coop_tp_send(tp, to, COOP_WIRE_CARRIER, message(1100, 1400), 1400);
    CHECK(took == COOP_TP_BUDGET && !coop_tp_budget(tp, to), "a full budget of full packets is handed to the OS");
    quiet(500);
    int arrived = tagged(&games[game_of(to)], 1100);
    printf("a full budget in one pass: %d of %d packets arrived\n", arrived, COOP_TP_BUDGET);
#ifdef _WIN32
    CHECK(arrived == COOP_TP_BUDGET && !coop_tp_overflowed(games[game_of(to)].tp), "and all of it arrives");
#else
    // Linux gives a socket at most net.core.rmem_max, which is less than was asked for unless the system raised it.
    CHECK(arrived > 0, "and arrives, as far as the OS's buffers hold it");
#endif
}

static void test_hub_checks(void) {
    // Game 3 leaves and a bare socket takes its seat once the hub lets it go.
    unsigned left = coop_tp_self(games[3].tp);
    coop_tp_close(games[3].tp);
    games[3].tp = NULL;
    for (int i = 0; i < 3; i++) {
        CHECK(wait_event(i, COOP_TP_PEER_LEFT, left, 1), "game %d heard that %u left", i, left);
        CHECK(last(&games[i], COOP_TP_PEER_LEFT)->reason == COOP_HUB_LEFT, "with the reason: it said so");
        CHECK(!coop_tp_budget(games[i].tp, left) && !coop_tp_send(games[i].tp, left, COOP_WIRE_STATE, "x", 1),
              "and sends it nothing more");
    }
    Bare bare = {0};
    CHECK(bare_join(&bare) && bare.self == left, "the seat is taken again after the hold");
    for (int i = 0; i < 3; i++)
        CHECK(wait_event(i, COOP_TP_PEER_JOINED, left, 2), "game %d heard of the new member", i);

    // A wrong src, a stale generation, an oversize datagram and a CARRIER to all are dropped by the hub; the good
    // message sent after them is the next thing the receiver gets.
    unsigned to = coop_tp_self(games[1].tp);
    int before = count(&games[1], COOP_TP_MESSAGE, 0);
    CoopWireHeader good = {.kind = COOP_WIRE_CARRIER, .src = (uint8_t)bare.self, .dst = (uint8_t)to,
                           .generation = bare.generation};
    CoopWireHeader h = good;
    h.src = (uint8_t)(to == 1 ? 3 : 1);
    bare_send(&bare, h, message(2000, 64), 64);                         // another member's id
    h = good, h.generation = (uint16_t)(bare.generation - 1);
    bare_send(&bare, h, message(2001, 64), 64);                         // the generation before
    bare_send(&bare, good, message(2002, COOP_TP_DATAGRAM), COOP_TP_DATAGRAM);  // 16 bytes too long
    h = good, h.dst = 0;
    bare_send(&bare, h, message(2003, 64), 64);                         // CARRIER to all
    h = good, h.sequence = 1;
    bare_send(&bare, h, message(2004, 64), 64);
    CHECK(wait_tag(1, 2004, 1), "the good datagram arrived");
    quiet(100);
    CHECK(count(&games[1], COOP_TP_MESSAGE, 0) == before + 1, "and none of the four before it");
    for (int i = 0; i < 3; i++)
        for (uint32_t tag = 2000; tag < 2004; tag++) CHECK(!tagged(&games[i], tag), "game %d never saw %u", i, tag);

    // "To all" is a destination of its own at the receiver: the first halves of a message to all and of a message to
    // this game alone, both with split id 5, then the second halves. Each joins with its own half.
    static uint8_t whole[2][200];
    for (int k = 0; k < 2; k++) memcpy(whole[k], message(2010 + k, 200), 200);
    for (int part = 0; part < 2; part++)
        for (int k = 0; k < 2; k++) {
            h = good, h.kind = COOP_WIRE_STATE, h.dst = (uint8_t)(k ? to : 0), h.sequence = 10 + part, h.split_id = 5;
            h.part = (uint8_t)part, h.parts = 2;
            bare_send(&bare, h, whole[k] + part * 100, 100);
        }
    CHECK(wait_tag(1, 2010, 1) && wait_tag(1, 2011, 1), "a split message to all and one to this game do not mix");

    // And at the sender: its datagrams to all, to the bare member and to a third member each count their own
    // sequence and split id, without a gap, whatever is sent in between. The bare member is new, so its count is at 0.
    unsigned third = to == 1 ? 3 : 1;
    for (int i = 0; i < 3; i++) {
        coop_tp_send(games[1].tp, 0, COOP_WIRE_STATE, message(2020, 3000), 3000);
        coop_tp_send(games[1].tp, third, COOP_WIRE_STATE, message(2021, 3000), 3000);
        coop_tp_send(games[1].tp, bare.self, COOP_WIRE_STATE, message(2022, 3000), 3000);
    }
    int got[2] = {0, 0}, in_order = 1;
    uint32_t first_sequence[2] = {0, 0};
    uint16_t first_split[2] = {0, 0};
    for (uint64_t t0 = plat_now_ms(); plat_now_ms() - t0 < WAIT && got[0] + got[1] < 18;) {
        uint8_t in[COOP_TP_DATAGRAM];
        uint64_t from;
        const uint8_t *body;
        size_t size;
        int n = plat_udp_recv(bare.socket, &from, in, sizeof in, 50);
        if (n <= 0 || !coop_wire_get(in, (size_t)n, &h, &body, &size) || h.kind != COOP_WIRE_STATE || h.src != to)
            continue;
        int k = h.dst != 0;                             // 0: to all, 1: to the bare member
        if (!got[k]) first_sequence[k] = h.sequence, first_split[k] = h.split_id;
        in_order &= h.sequence == first_sequence[k] + got[k] && h.split_id == (uint16_t)(first_split[k] + got[k] / 3) &&
                    h.part == got[k] % 3 && h.parts == 3;
        got[k]++;
    }
    CHECK(got[0] == 9 && got[1] == 9, "the bare member got 9 datagrams to all, 9 to itself (%d, %d)", got[0], got[1]);
    CHECK(in_order, "each destination's sequence and split id go up by one, on their own");
    CHECK(first_sequence[1] == 0 && first_split[1] == 0, "and a new member's start at 0");
    quiet(100);

    // The bare member falls silent: after loss_ms the hub gives it up and says why.
    for (int i = 0; i < 25; i++) bare_alive(&bare), quiet(100);     // well past loss_ms
    CHECK(count(&games[0], COOP_TP_PEER_LEFT, left) == 1, "a member that answers stays");
    for (int i = 0; i < 3; i++) {
        CHECK(wait_event(i, COOP_TP_PEER_LEFT, left, 2), "game %d heard that the silent member is gone", i);
        CHECK(last(&games[i], COOP_TP_PEER_LEFT)->reason == COOP_HUB_LOST, "with the reason: lost");
    }
    plat_udp_close(bare.socket);
}

static int two_and_three(void) { return tagged(&games[1], 3000) >= 40 && tagged(&games[2], 3001) >= 40; }

static void test_loading_game(void) {
    // The creator's game does not poll for twice the loss time, as while it loads. Its threads keep it in the room
    // and keep the hub forwarding between the others.
    unsigned a = coop_tp_self(games[1].tp), b = coop_tp_self(games[2].tp);
    CoopTp *creator = games[0].tp;
    games[0].tp = NULL;                                 // until() and quiet() leave it alone
    uint64_t t0 = plat_now_ms();
    int sent = 0;
    while (plat_now_ms() - t0 < 3000) {
        if (sent < 40) {
            coop_tp_send(games[1].tp, b, COOP_WIRE_CARRIER, message(3001, 1400), 1400);
            coop_tp_send(games[2].tp, a, COOP_WIRE_CARRIER, message(3000, 1400), 1400);
            coop_tp_send(games[1].tp, 1, COOP_WIRE_STATE, message(3002, 200), 200);
            sent++;
        }
        quiet(50);
    }
    CHECK(until(two_and_three), "the others exchanged 40 packets each way meanwhile");
    CHECK(!count(&games[1], COOP_TP_ENDED, 0) && !count(&games[2], COOP_TP_ENDED, 0) &&
              !count(&games[1], COOP_TP_PEER_LEFT, 1), "and nobody lost the creator");
    games[0].tp = creator;
    CHECK(wait_tag(0, 3002, 40), "the creator finds what was sent to it meanwhile, on its next polls");
    CHECK(!count(&games[0], COOP_TP_ENDED, 0) && !coop_tp_overflowed(creator), "still a member, nothing dropped");
}

static void test_overflow(void) {
    // A game that does not poll while more arrives than the queue holds loses the oldest messages and counts them;
    // the news about the room is kept.
    CoopTp *sleeper = games[2].tp;
    unsigned to = coop_tp_self(sleeper);
    games[2].tp = NULL;
    for (int i = 0; i < COOP_TP_QUEUE + 200; i++) {
        coop_tp_send(games[1].tp, to, COOP_WIRE_STATE, message(3500, 32), 32);
        if (i % 16 == 15) quiet(2);                     // no faster than the OS's socket buffer takes
    }
    games[3].tp = join_room();                          // and a member joins meanwhile
    CHECK(wait_event(3, COOP_TP_JOINED, 0, 1), "a new game joined");
    quiet(300);
    games[2].tp = sleeper;
    CHECK(wait_event(2, COOP_TP_PEER_JOINED, coop_tp_self(games[3].tp), 3), "the sleeper still hears of the join");
    CHECK(coop_tp_overflowed(sleeper) > 0, "and what it lost is counted");
    CHECK(tagged(&games[2], 3500) <= COOP_TP_QUEUE, "at most a queue of messages was kept");
}

static void test_end(void) {
    // The creator closes: the room ends for everyone, with the reason.
    coop_tp_close(games[0].tp);
    games[0].tp = NULL;
    for (int i = 1; i < GAMES; i++) {
        CHECK(wait_event(i, COOP_TP_ENDED, 0, 1), "game %d heard the room end", i);
        CHECK(last(&games[i], COOP_TP_ENDED)->reason == COOP_HUB_CLOSED, "with the reason: closed");
        int n = games[i].n;
        CHECK(!coop_tp_send(games[i].tp, 1, COOP_WIRE_STATE, "x", 1) && !coop_tp_budget(games[i].tp, 1),
              "nothing is sent after the end");
        quiet(50);
        CHECK(games[i].n == n, "and nothing follows ENDED");
        coop_tp_close(games[i].tp);
        games[i].tp = NULL;
    }
    for (int i = 0; i < GAMES + 2; i++) games[i].n = 0;

    // The port is free again, and a room's next session opens with the generation it is given.
    games[0].tp = coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .create = 1, .capacity = 2,
                                               .port = (uint16_t)port, .generation_set = 1, .generation = 0x8001,
                                               .alive_ms = 100, .loss_ms = 600});
    CHECK(games[0].tp, "a second room opens on the same port");
    if (!games[0].tp) return;
    CHECK(!coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .create = 1, .capacity = 2,
                                        .port = (uint16_t)port}), "and a third on that port does not");
    games[1].tp = coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .port = (uint16_t)port, .alive_ms = 100,
                                               .loss_ms = 600});
    CHECK(wait_event(1, COOP_TP_PEER_JOINED, 1, 1) && wait_event(0, COOP_TP_PEER_JOINED, 2, 1), "two games in it");
    CHECK(coop_tp_generation(games[0].tp) == 0x8001 && coop_tp_generation(games[1].tp) == 0x8001,
          "both have the generation asked for");
    games[2].tp = join_room();
    CHECK(wait_event(2, COOP_TP_ENDED, 0, 1) && last(&games[2], COOP_TP_ENDED)->reason == COOP_TP_FULL,
          "a room of two is full with two");
    coop_tp_close(games[2].tp);
    games[2].tp = NULL;

    // The creator's process is gone without a word (its threads stop here without the hub's goodbye being heard:
    // the joiner's socket is the one that closes). What is left is a game whose hub never answers again.
    coop_tp_close(games[1].tp);
    coop_tp_close(games[0].tp);
    games[0].tp = games[1].tp = NULL;
    for (int i = 0; i < GAMES + 2; i++) games[i].n = 0;
    uint64_t t0 = plat_now_ms();
    games[1].tp = coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .port = (uint16_t)port, .alive_ms = 100,
                                               .loss_ms = 600});
    CHECK(wait_event(1, COOP_TP_ENDED, 0, 1) && last(&games[1], COOP_TP_ENDED)->reason == COOP_TP_NO_ANSWER,
          "a hub that never answers ends the room: no answer");
    CHECK(plat_now_ms() - t0 >= 600, "not before loss_ms");
    coop_tp_close(games[1].tp);
    games[1].tp = NULL;

    // What open refuses.
    CHECK(!coop_tp_open(&(CoopTpConfig){.backend = 0, .create = 1, .capacity = 4}), "no backend");
    CHECK(!coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK}), "joining needs a port");
    CHECK(!coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .create = 1, .capacity = 1}), "a room of one");
    CHECK(!coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .create = 1, .capacity = 5}), "a room of five");
    CHECK(!coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .create = 1, .capacity = 2, .alive_ms = 600,
                                        .loss_ms = 600}) &&
              !coop_tp_open(&(CoopTpConfig){.backend = COOP_TP_LOOPBACK, .create = 1, .capacity = 2, .alive_ms = 10000}),
          "a keep-alive no faster than the loss time");
    coop_tp_close(NULL);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    test_room();
    if (!failures) test_messages();
    if (!failures) test_budget();
    if (!failures) test_hub_checks();
    if (!failures) test_loading_game();
    if (!failures) test_overflow();
    if (!failures) test_end();
    if (!failures) test_fake_hub();
    plat_udp_close(fake.socket);
    for (int i = 0; i < GAMES + 2; i++) coop_tp_close(games[i].tp);
    printf("coop_transport_check: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
