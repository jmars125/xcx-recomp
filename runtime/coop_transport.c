// The co-op transport (coop_transport.h, docs/sim-online/transport.md): joining the room, the keep-alive, sending and
// receiving whole messages, and the hub's thread in the game that created the room.
//
// Two views of the room. The transport's thread hears the hub and keeps the room as the hub last described it (the
// `net` fields, under `lock`). The game sees the room as the events it has polled describe it (the `game` fields),
// so that a message and the news that its sender joined or left always reach it in the order they happened.
#include "coop_transport.h"

#include <stdlib.h>
#include <string.h>

#include "platform/platform.h"

enum { OPENING, MEMBER, ENDED };
enum { DATAGRAM = 0 };              // an Entry's type besides the COOP_TP_ events: a received datagram, not yet joined
enum { HELLO_MS = 250, HUB_TICK_MS = 50, WAIT_MS = 10 };

typedef struct {
    uint8_t type, peer, creator, reason;
    uint16_t generation;
    uint16_t size;
    uint8_t bytes[COOP_TP_DATAGRAM];
} Entry;

_Static_assert(COOP_TP_PACKET <= 2 * (COOP_TP_DATAGRAM - COOP_WIRE_HEADER),
               "COOP_TP_QUEUE counts two datagrams to a packet");

struct CoopTp {
    CoopTpConfig config;
    PlatUdp *socket;
    uint64_t hub;                   // the hub's address
    PlatThread *thread;
    int stop;                       // atomic: set by coop_tp_close

    // The creator's hub. After its thread started only that thread touches `room`.
    CoopHub room;
    PlatUdp *room_socket;
    PlatThread *room_thread;
    int room_stop;                  // atomic

    PlatMutex lock;                 // everything down to `overflowed`
    struct {
        int state;                  // OPENING, MEMBER, ENDED
        uint8_t end_reason;         // with ENDED: the reason. The end is no queue entry, so it cannot be lost with one
        uint8_t self, creator, roster, seating[COOP_MAX_PEERS];
        uint16_t generation;
        uint64_t token, nonce, cookie;
        // Times, ms. `opened`: the join began. `heard`: the hub last sent something this game took. `hello` and
        // `alive`: this game last said them.
        uint64_t opened, heard, hello, alive;
        uint32_t sequence;          // of this game's CONTROL datagrams
    } net;
    Entry *queue;                   // a ring of COOP_TP_QUEUE
    unsigned first, count;
    uint64_t overflowed;

    // The game's thread only.
    struct {
        int ended;
        uint8_t self, creator, roster;
        uint16_t generation;
        uint32_t sequence[COOP_MAX_PEERS + 1];   // per destination; [0] is "to all"
        uint16_t split[COOP_MAX_PEERS + 1];
        unsigned sent[COOP_MAX_PEERS + 1];       // CARRIER messages in this pass
    } game;
    CoopWireJoin *join;             // [peer - 1][0: to this game, 1: to all]
};

static void put64(uint8_t *p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static uint64_t get64(const uint8_t *p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)p[i] << (8 * i);
    return v;
}

static uint64_t random64(void *unused) {
    uint64_t v = 0;
    (void)unused;
    plat_random(&v, sizeof v);      // coop_tp_open has seen it work
    return v;
}

// ---- the creator's hub, on its own thread

static void room_send(void *context, uint64_t to, const uint8_t *datagram, size_t size) {
    plat_udp_send(((CoopTp *)context)->room_socket, to, datagram, size);
}

static void room_main(void *arg) {
    CoopTp *tp = arg;
    uint8_t buf[COOP_TP_DATAGRAM + 1];
    uint64_t from = 0, ticked = plat_now_ms();
    while (!__atomic_load_n(&tp->room_stop, __ATOMIC_ACQUIRE)) {
        // A datagram longer than the buffer comes back as that length plus one, which the hub drops as oversize.
        int n = plat_udp_recv(tp->room_socket, &from, buf, COOP_TP_DATAGRAM, WAIT_MS);
        uint64_t now = plat_now_ms();
        if (n > 0) coop_hub_receive(&tp->room, from, buf, (size_t)n, now);
        else if (n < 0) plat_sleep_ms(WAIT_MS);
        if (now - ticked >= HUB_TICK_MS) {
            coop_hub_tick(&tp->room, now);
            ticked = now;
        }
    }
    coop_hub_close(&tp->room, COOP_HUB_CLOSED);     // the creator is leaving: every member is told
}

// ---- the transport's thread

// Appends an event or a datagram for the next poll. Called with the lock held.
static Entry *push(CoopTp *tp, unsigned type) {
    if (tp->count == COOP_TP_QUEUE) {
        // The game has not polled for a long while. Room events must not be lost, so the oldest datagram goes; the
        // game's own resends make up for it.
        for (unsigned i = 0; i < tp->count; i++) {
            Entry *e = &tp->queue[(tp->first + i) % COOP_TP_QUEUE];
            if (e->type != DATAGRAM) continue;
            for (unsigned k = i; k > 0; k--)
                tp->queue[(tp->first + k) % COOP_TP_QUEUE] = tp->queue[(tp->first + k - 1) % COOP_TP_QUEUE];
            tp->first = (tp->first + 1) % COOP_TP_QUEUE, tp->count--;
            tp->overflowed++;
            break;
        }
        if (tp->count == COOP_TP_QUEUE) {
            tp->overflowed++;
            return NULL;
        }
    }
    Entry *e = &tp->queue[(tp->first + tp->count++) % COOP_TP_QUEUE];
    e->type = (uint8_t)type, e->peer = e->creator = e->reason = 0, e->generation = 0, e->size = 0;
    return e;
}

// One CONTROL datagram to the hub: the message, this game's token unless it is HELLO, then `rest`.
static void say(CoopTp *tp, unsigned message, const uint8_t *rest, size_t rest_size) {
    uint8_t out[COOP_HUB_CONTROL_MAX];
    CoopWireHeader h = {.version = COOP_WIRE_VERSION, .kind = COOP_WIRE_CONTROL, .parts = 1,
                        .src = message == COOP_HUB_HELLO ? 0 : tp->net.self, .generation = tp->net.generation,
                        .sequence = tp->net.sequence++};
    size_t n = COOP_WIRE_HEADER;
    if (!coop_wire_put(&h, out)) return;
    out[n++] = (uint8_t)message;
    if (message != COOP_HUB_HELLO) put64(out + n, tp->net.token), n += 8;
    if (rest_size) memcpy(out + n, rest, rest_size);
    plat_udp_send(tp->socket, tp->hub, out, n + rest_size);
}

// The room is over for this game. The end waits outside the queue, as the state and its reason: coop_tp_poll reports
// it once the queue is empty, so it comes after everything received before it and a full queue cannot lose it.
static void ended(CoopTp *tp, unsigned reason) {
    if (tp->net.state == ENDED) return;
    // An overrun is this game's own doing, and the hub still counts it a member: it is told, as when a game closes.
    if (tp->net.state == MEMBER && reason == COOP_TP_OVERRUN) say(tp, COOP_HUB_END, (uint8_t[]){COOP_HUB_LEFT}, 1);
    tp->net.state = ENDED;
    tp->net.end_reason = (uint8_t)reason;
}

// A room event for the next poll. When the queue holds nothing but room events it cannot be kept, and without it
// the game would know a room that does not exist: the room ends for this game instead.
static void event(CoopTp *tp, unsigned type, unsigned peer, unsigned reason) {
    if (tp->net.state == ENDED) return;
    Entry *e = push(tp, type);
    if (!e) {
        ended(tp, COOP_TP_OVERRUN);
        return;
    }
    e->peer = (uint8_t)peer, e->reason = (uint8_t)reason;
    e->creator = tp->net.creator, e->generation = tp->net.generation;
}

static void say_hello(CoopTp *tp, uint64_t now) {
    uint8_t rest[COOP_HUB_HELLO_SIZE - 1];
    put64(rest, tp->net.nonce);
    put64(rest + 8, tp->net.cookie);
    say(tp, COOP_HUB_HELLO, rest, sizeof rest);
    tp->net.hello = now;
}

// The hub described the room: `roster`, and the seating numbers of every seat (`one` 0) or of seat `one` alone.
// Whatever differs from what this game was told before becomes PEER_LEFT and PEER_JOINED events. A seat whose
// seating number changed has another member than before, even with the same peer id.
static void membership(CoopTp *tp, unsigned roster, const uint8_t *seating, unsigned one, unsigned reason) {
    for (unsigned k = 0; k < COOP_MAX_PEERS; k++) {
        unsigned bit = 1u << k, was = tp->net.roster & bit, is = roster & bit;
        int told = !one || one == k + 1;            // this message carries seat k's seating number
        uint8_t number = told ? seating[one ? 0 : k] : tp->net.seating[k];
        if (was && (!is || number != tp->net.seating[k])) {
            tp->net.roster &= (uint8_t)~bit;
            if (k + 1 == tp->net.self) {
                ended(tp, COOP_HUB_NOT_MEMBER);     // the hub no longer lists this game
                return;
            }
            event(tp, COOP_TP_PEER_LEFT, k + 1, told && one ? reason : 0);
        }
        if (is && !(tp->net.roster & bit)) {
            tp->net.roster |= (uint8_t)bit;
            tp->net.seating[k] = number;
            event(tp, COOP_TP_PEER_JOINED, k + 1, 0);
        } else if (!is) {
            tp->net.seating[k] = number;
        }
    }
}

// 1 for a peer id that names a seat the roster has seated.
static int seated(unsigned roster, unsigned peer) {
    return peer >= 1 && peer <= COOP_MAX_PEERS && (roster >> (peer - 1) & 1);
}

// A CONTROL datagram from the hub. 1 when it was taken: a message this game acts on or could have acted on, for its
// nonce or its generation. Anything else is no word from this game's hub. Called with the lock held.
static int control(CoopTp *tp, const CoopWireHeader *h, const uint8_t *body, size_t size, uint64_t now) {
    unsigned message = size ? body[0] : 0;
    if (h->src || h->parts != 1 || tp->net.state == ENDED) return 0;
    if (message == COOP_HUB_END && size == COOP_HUB_ENDED_SIZE) {
        // To a joiner: taken as it is, so that one whose WELCOME was lost still hears the room close. To a member by
        // its peer id: in the room's generation. To dst 0, "you hold no seat here": whatever the generation, because
        // the hub that says it may be the next room on this port, which never had this game.
        if (tp->net.state == MEMBER && h->dst && (h->dst != tp->net.self || h->generation != tp->net.generation))
            return 0;
        ended(tp, body[COOP_HUB_ENDED_REASON]);
        return 1;
    }
    if (tp->net.state == OPENING) {
        // Only an answer to this game's own HELLO, told by the nonce, is taken.
        if (message == COOP_HUB_CHALLENGE && size == COOP_HUB_CHALLENGE_SIZE &&
            get64(body + COOP_HUB_CHALLENGE_NONCE) == tp->net.nonce) {
            tp->net.cookie = get64(body + COOP_HUB_CHALLENGE_COOKIE);
            say_hello(tp, now);
        } else if (message == COOP_HUB_FULL && size == COOP_HUB_FULL_SIZE &&
                   get64(body + COOP_HUB_FULL_NONCE) == tp->net.nonce) {
            ended(tp, COOP_TP_FULL);
        } else if (message == COOP_HUB_WELCOME && size == COOP_HUB_WELCOME_SIZE &&
                   get64(body + COOP_HUB_WELCOME_NONCE) == tp->net.nonce && h->dst == body[COOP_HUB_WELCOME_PEER] &&
                   // this game and the creator are members by the roster it carries: the layers above index by both
                   seated(body[COOP_HUB_WELCOME_ROSTER], body[COOP_HUB_WELCOME_PEER]) &&
                   seated(body[COOP_HUB_WELCOME_ROSTER], body[COOP_HUB_WELCOME_CREATOR])) {
            tp->net.state = MEMBER;
            tp->net.self = body[COOP_HUB_WELCOME_PEER], tp->net.creator = body[COOP_HUB_WELCOME_CREATOR];
            tp->net.generation = h->generation;     // a joiner learns the room's generation here
            tp->net.token = get64(body + COOP_HUB_WELCOME_TOKEN);
            tp->net.alive = now;
            // The game hears of its own seat first, then of the members that were there before it.
            tp->net.roster = (uint8_t)(1u << (tp->net.self - 1));
            tp->net.seating[tp->net.self - 1] = body[COOP_HUB_WELCOME_SEATINGS + tp->net.self - 1];
            event(tp, COOP_TP_JOINED, tp->net.self, 0);
            membership(tp, body[COOP_HUB_WELCOME_ROSTER], body + COOP_HUB_WELCOME_SEATINGS, 0, 0);
        } else {
            return 0;
        }
        return 1;
    }
    if (h->generation != tp->net.generation || (h->dst && h->dst != tp->net.self)) return 0;
    if (message == COOP_HUB_ALIVE && size == COOP_HUB_ALIVE_ANSWER_SIZE) {
        membership(tp, body[COOP_HUB_ALIVE_ROSTER], body + COOP_HUB_ALIVE_SEATINGS, 0, 0);
    } else if (message == COOP_HUB_PEER_JOINED && size == COOP_HUB_PEER_JOINED_SIZE) {
        unsigned peer = body[COOP_HUB_PEER_JOINED_PEER];
        if (peer >= 1 && peer <= COOP_MAX_PEERS && body[COOP_HUB_PEER_JOINED_SEATED])
            membership(tp, tp->net.roster | 1u << (peer - 1), body + COOP_HUB_PEER_JOINED_SEATING, peer, 0);
    } else if (message == COOP_HUB_PEER_LEFT && size == COOP_HUB_PEER_LEFT_SIZE) {
        unsigned peer = body[COOP_HUB_PEER_LEFT_PEER];
        // About the member this game knows in that seat, or a late notice about one before it.
        if (peer >= 1 && peer <= COOP_MAX_PEERS && body[COOP_HUB_PEER_LEFT_SEATING] == tp->net.seating[peer - 1])
            membership(tp, tp->net.roster & ~(1u << (peer - 1)), body + COOP_HUB_PEER_LEFT_SEATING, peer,
                       body[COOP_HUB_PEER_LEFT_REASON]);
    } else {
        return 0;
    }
    return 1;
}

static void received(CoopTp *tp, const uint8_t *datagram, size_t size, uint64_t now) {
    CoopWireHeader h;
    const uint8_t *body;
    size_t body_size;
    if (size > COOP_TP_DATAGRAM || !coop_wire_get(datagram, size, &h, &body, &body_size)) return;
    // Only what is taken counts as hearing from the hub. Another room's hub on the same port answers a member of
    // the room before it too, and that must not keep the old room alive for this game.
    if (h.kind == COOP_WIRE_CONTROL) {
        if (control(tp, &h, body, body_size, now)) tp->net.heard = now;
        return;
    }
    // What the hub forwards: from a member this game knows, in this generation, to this game or (STATE) to all.
    // On loopback the sender is the header's src: the hub checked it against the address it came from.
    if (tp->net.state != MEMBER || h.generation != tp->net.generation || h.src < 1 || h.src > COOP_MAX_PEERS ||
        h.src == tp->net.self || !(tp->net.roster >> (h.src - 1) & 1) ||
        (h.dst ? h.dst != tp->net.self : h.kind != COOP_WIRE_STATE))
        return;
    tp->net.heard = now;
    Entry *e = push(tp, DATAGRAM);
    if (!e) return;
    e->size = (uint16_t)size;
    memcpy(e->bytes, datagram, size);
}

static void transport_main(void *arg) {
    CoopTp *tp = arg;
    uint8_t buf[COOP_TP_DATAGRAM + 1];
    uint64_t from = 0;
    while (!__atomic_load_n(&tp->stop, __ATOMIC_ACQUIRE)) {
        int n = plat_udp_recv(tp->socket, &from, buf, COOP_TP_DATAGRAM, WAIT_MS);
        uint64_t now = plat_now_ms();
        if (n < 0) plat_sleep_ms(WAIT_MS);
        plat_mutex_lock(&tp->lock);
        if (n > 0 && from == tp->hub) received(tp, buf, (size_t)n, now);    // only the hub talks to a transport
        // A join has loss_ms from its beginning, whatever the hub said meanwhile (a CHALLENGE each time and never a
        // seat). A member has it from the last word of its hub.
        uint64_t since = tp->net.state == OPENING ? tp->net.opened : tp->net.heard;
        if (tp->net.state != ENDED && now - since >= tp->config.loss_ms) {
            ended(tp, COOP_TP_NO_ANSWER);
        } else if (tp->net.state == OPENING && now - tp->net.hello >= HELLO_MS) {
            say_hello(tp, now);
        } else if (tp->net.state == MEMBER && now - tp->net.alive >= tp->config.alive_ms) {
            say(tp, COOP_HUB_ALIVE, NULL, 0);
            tp->net.alive = now;
        }
        plat_mutex_unlock(&tp->lock);
    }
}

// ---- the game's side

CoopTp *coop_tp_open(const CoopTpConfig *config) {
    uint64_t probe;
    if (config->backend != COOP_TP_LOOPBACK || (!config->create && !config->port) || !plat_random(&probe, sizeof probe))
        return NULL;
    CoopTp *tp = calloc(1, sizeof *tp);
    if (!tp) return NULL;
    tp->config = *config;
    if (!tp->config.alive_ms) tp->config.alive_ms = 1000;
    if (!tp->config.loss_ms) tp->config.loss_ms = 10000;
    if (!tp->config.hold_ms) tp->config.hold_ms = 5000;
    if (tp->config.alive_ms >= tp->config.loss_ms) {    // the hub would give up a member that keeps its time
        free(tp);
        return NULL;
    }
    tp->queue = malloc(COOP_TP_QUEUE * sizeof *tp->queue);
    tp->join = calloc(COOP_MAX_PEERS * 2, sizeof *tp->join);
    tp->socket = plat_udp_open(PLAT_UDP_LOCALHOST, 0, COOP_TP_SOCKET_BUFFER);
    uint64_t now = plat_now_ms();
    tp->net.nonce = random64(NULL);
    tp->net.opened = tp->net.heard = now;
    int ok = tp->queue && tp->join && tp->socket;
    if (ok && config->create) {
        // The room is opened for this game's own socket and nonce before the hub hears anyone: whatever arrives
        // first, this game is the creator.
        CoopHubConfig room = {.capacity = config->capacity, .datagram_max = COOP_TP_DATAGRAM,
                              .generation = config->generation_set ? config->generation : (uint16_t)random64(NULL),
                              .loss_ms = tp->config.loss_ms, .hold_ms = tp->config.hold_ms,
                              .creator_address = plat_udp_address(PLAT_UDP_LOCALHOST, plat_udp_port(tp->socket)),
                              .creator_nonce = tp->net.nonce, .send = room_send, .context = tp, .token = random64};
        tp->room_socket = plat_udp_open(PLAT_UDP_LOCALHOST, config->port, COOP_TP_SOCKET_BUFFER);
        ok = tp->room_socket && coop_hub_open(&tp->room, &room, now);
        if (ok) tp->room_thread = plat_thread_new(room_main, tp, "coop hub");
        ok = ok && tp->room_thread;
    }
    if (ok) {
        tp->hub = plat_udp_address(PLAT_UDP_LOCALHOST, config->create ? plat_udp_port(tp->room_socket) : config->port);
        tp->thread = plat_thread_new(transport_main, tp, "coop transport");
    }
    if (!ok || !tp->thread) {
        coop_tp_close(tp);
        return NULL;
    }
    return tp;
}

void coop_tp_close(CoopTp *tp) {
    if (!tp) return;
    if (tp->thread) {
        __atomic_store_n(&tp->stop, 1, __ATOMIC_RELEASE);
        plat_thread_join(tp->thread);
        // A member that leaves says so; if that is lost, the hub gives it up after loss_ms. The creator's hub tells
        // everyone as its thread stops, below.
        if (tp->net.state == MEMBER && !tp->room_thread) say(tp, COOP_HUB_END, (uint8_t[]){COOP_HUB_LEFT}, 1);
    }
    if (tp->room_thread) {
        __atomic_store_n(&tp->room_stop, 1, __ATOMIC_RELEASE);
        plat_thread_join(tp->room_thread);
    }
    plat_udp_close(tp->room_socket);
    plat_udp_close(tp->socket);
    free(tp->join);
    free(tp->queue);
    free(tp);
}

static int member(const CoopTp *tp, unsigned dst) {
    return dst >= 1 && dst <= COOP_MAX_PEERS && dst != tp->game.self && (tp->game.roster >> (dst - 1) & 1);
}

static int emit(void *context, const uint8_t *datagram, size_t size) {
    CoopTp *tp = context;
    return plat_udp_send(tp->socket, tp->hub, datagram, size);
}

int coop_tp_send(CoopTp *tp, unsigned dst, unsigned kind, const void *bytes, size_t size) {
    if (!tp->game.self || tp->game.ended || (dst ? !member(tp, dst) : kind != COOP_WIRE_STATE) ||
        (kind != COOP_WIRE_CARRIER && kind != COOP_WIRE_STATE && kind != COOP_WIRE_LINK))
        return 0;
    // One sequence and one split id per destination, "to all" being one of its own (wire.md, "Counting").
    CoopWireHeader h = {.version = COOP_WIRE_VERSION, .kind = (uint8_t)kind, .src = tp->game.self, .dst = (uint8_t)dst,
                        .generation = tp->game.generation, .sequence = tp->game.sequence[dst],
                        .split_id = tp->game.split[dst]};
    unsigned parts = coop_wire_split(&h, bytes, size, COOP_TP_DATAGRAM, emit, tp, &tp->game.sequence[dst]);
    if (parts != 1) tp->game.split[dst]++;          // used, or spent on a message that stopped half way
    if (parts && kind == COOP_WIRE_CARRIER) tp->game.sent[dst]++;
    return parts != 0;
}

unsigned coop_tp_budget(const CoopTp *tp, unsigned dst) {
    if (tp->game.ended || !member(tp, dst)) return 0;
    return tp->game.sent[dst] < COOP_TP_BUDGET ? COOP_TP_BUDGET - tp->game.sent[dst] : 0;
}

void coop_tp_poll(CoopTp *tp, CoopTpPoll callback, void *context) {
    Entry e;
    memset(tp->game.sent, 0, sizeof tp->game.sent);
    for (;;) {
        unsigned end = 0;
        plat_mutex_lock(&tp->lock);
        int any = tp->count != 0;
        if (any) {
            e = tp->queue[tp->first];
            tp->first = (tp->first + 1) % COOP_TP_QUEUE, tp->count--;
        } else if (tp->net.state == ENDED && !tp->game.ended) {
            end = tp->net.end_reason;               // the transport's thread queues nothing after the end
        }
        plat_mutex_unlock(&tp->lock);
        if (!any) {
            if (!end) return;
            tp->game.ended = 1;
            tp->game.roster = 0;
            CoopTpEvent last = {.type = COOP_TP_ENDED, .peer = tp->game.self, .creator = tp->game.creator,
                                .reason = (uint8_t)end};
            callback(context, &last);
            return;                                 // nothing follows it, and nothing here reads tp after it
        }
        CoopTpEvent out = {.type = e.type, .peer = e.peer, .creator = e.creator, .reason = e.reason};
        if (e.type == DATAGRAM) {
            CoopWireHeader h;
            const uint8_t *body;
            size_t body_size;
            // A datagram queued before the news that its sender left is from a member the game still knows.
            if (!coop_wire_get(e.bytes, e.size, &h, &body, &body_size) || !member(tp, h.src)) continue;
            if (coop_wire_join(&tp->join[(h.src - 1) * 2 + !h.dst], &h, body, body_size, &out.bytes, &out.size) != 1)
                continue;
            out.type = COOP_TP_MESSAGE, out.peer = h.src, out.kind = h.kind, out.to_all = !h.dst;
            out.creator = tp->game.creator;
        } else if (e.type == COOP_TP_JOINED) {
            tp->game.self = e.peer, tp->game.creator = e.creator, tp->game.generation = e.generation;
            tp->game.roster |= (uint8_t)(1u << (e.peer - 1));
        } else {
            // Another member in that seat, or none: nothing half-joined from the one before may meet what comes
            // next, and the counters towards it start again.
            unsigned bit = 1u << (e.peer - 1);
            tp->game.roster = (uint8_t)(e.type == COOP_TP_PEER_JOINED ? tp->game.roster | bit : tp->game.roster & ~bit);
            memset(&tp->join[(e.peer - 1) * 2], 0, 2 * sizeof *tp->join);
            tp->game.sequence[e.peer] = 0, tp->game.split[e.peer] = 0, tp->game.sent[e.peer] = 0;
        }
        callback(context, &out);
    }
}

unsigned coop_tp_self(const CoopTp *tp) { return tp->game.self; }
unsigned coop_tp_creator(const CoopTp *tp) { return tp->game.creator; }
unsigned coop_tp_roster(const CoopTp *tp) { return tp->game.roster; }
unsigned coop_tp_generation(const CoopTp *tp) { return tp->game.generation; }
unsigned coop_tp_port(const CoopTp *tp) { return (unsigned)(tp->hub & 0xffff); }

uint64_t coop_tp_overflowed(const CoopTp *tp) {
    CoopTp *t = (CoopTp *)tp;
    plat_mutex_lock(&t->lock);
    uint64_t n = t->overflowed;
    plat_mutex_unlock(&t->lock);
    return n;
}
