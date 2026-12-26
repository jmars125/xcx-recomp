// The co-op transport (coop_transport.h, docs/sim-online/transport.md): joining the room, the keep-alive, sending and
// receiving whole messages, and the hub's thread in the game that created the room.
//
// Two views of the room. The transport's thread hears the hub and keeps the room as the hub last described it (the
// `net` fields, which are that thread's). The game sees the room as the events it has polled describe it (the `game`
// fields), so that a message and the news that its sender joined or left always reach it in the order they happened.
//
// The dtls backend adds one encrypted link per other member ("pairs" below). What the hub forwards is then a LINK
// datagram, and inside it is what `loopback` sends openly: a whole co-op datagram with its own header, or a control
// message between a joiner and the hub, which the creator's game passes on. docs/sim-online/transport.md, "The dtls
// backend", has the rules. A pair's `lock` may be taken with `room_lock` held, `lock` with nothing.
//
// The relay backend has the same pairs, and its hub on a server: no game runs one. What a game and the hub say to each
// other goes through a link of its own (coop_relay.h), which is the transport's thread's.
#include "coop_transport.h"

#include <stdlib.h>
#include <string.h>

#include "mbedtls/platform_util.h"
#include "platform/platform.h"

// WAITING: dtls and relay, this game has a provisional seat, and the link with the creator has to come up.
enum { OPENING, WAITING, MEMBER, ENDED };
enum { DATAGRAM = 0 };              // an Entry's type besides the COOP_TP_ events: a received datagram, not yet joined
enum { HELLO_MS = 250, HUB_TICK_MS = 50, WAIT_MS = 10 };
enum { REOPEN_MS = 500 };           // a link that failed is begun again this long after it was begun
// relay: a creator repeats what it says of a seat that waits; a server reads only so many messages a second of
// one game. A try that found the server busy is begun again after BUSY_MS. A second refusal in a row is believed: the
// word of it comes openly, so the first may be somebody else's. A link that broke off is begun again REOPEN_MS after it
// was begun, twice as long after each further one, BROKEN_DOUBLINGS times. Each pair link that is begun is one guess at
// the pair secret for whoever is at its other end, and that may be the server: it says who is in the room. After
// GUESSES of them that never came up a game begins one a GUESS_MS, whoever it is for.
enum { SEAT_MS = 250, BUSY_MS = 2000, REFUSALS = 2, BROKEN_DOUBLINGS = 3, GUESSES = 8, GUESS_MS = 1000 };
// An address whose joiner got no link up is not heard for PENALTY_MS, twice as long after each further time.
enum { PENALTIES = 64, PENALTY_MS = 250, PENALTY_DOUBLINGS = 7 };

typedef struct {
    uint8_t type, peer, creator, reason;
    uint8_t capacity;
    uint16_t generation;
    uint16_t size;
    uint8_t bytes[COOP_TP_DATAGRAM];
} Entry;

_Static_assert(COOP_TP_PACKET <= 2 * (COOP_TP_DATAGRAM - COOP_WIRE_HEADER),
               "COOP_TP_QUEUE counts two datagrams to a packet");
_Static_assert(COOP_TP_PACKET <= 2 * (COOP_LINK_MESSAGE - COOP_WIRE_HEADER), "on dtls too");
_Static_assert(COOP_LINK_DATAGRAM + COOP_WIRE_HEADER == COOP_TP_DATAGRAM, "a link's datagram is the hub's payload");

// The link with one other member. `lock` covers `link` and `direct`. The rest is the transport thread's; what the
// link's sending reads of it changes only while there is no link.
typedef struct {
    PlatMutex lock;
    CoopLink *link;                 // NULL: none
    CoopTp *tp;
    uint8_t self, peer;
    uint16_t generation;
    uint64_t direct;                // not 0: send there from the hub's socket instead of through the hub
    uint8_t seating;                // the peer's seating number: another one is another member
    int was_up;
    uint64_t address;               // at the creator, while the seat waits: where the joiner's HELLO came from
    uint64_t opened, heard, spoke;
    uint64_t decided;               // relay, at the creator: when it last said whether the seat counts
} Pair;

struct CoopTp {
    CoopTpConfig config;
    PlatUdp *socket;
    // The hub's address. A joiner that was given several takes the first that answers; until then this is the first of
    // them. Atomic: changes on the transport's thread, before the game hears JOINED.
    uint64_t hub;
    int settled;                    // the transport's thread: `hub` is where the hub answered, or the only address
    PlatThread *thread;
    int stop;                       // atomic: set by coop_tp_close

    // The creator's hub. On loopback only its own thread touches `room` once that has started.
    CoopHub room;
    PlatUdp *room_socket;
    PlatThread *room_thread;
    int room_stop;                  // atomic
    // `room` and `penalty` while the threads run: on dtls the transport's thread confirms seats and hands in the
    // control messages that came through the links.
    PlatMutex room_lock;
    struct {
        uint32_t ip4;
        unsigned times;             // 0: a free entry
        uint64_t until;
    } penalty[PENALTIES];

    // relay: the transport's thread's, and coop_tp_close's once that has stopped.
    CoopRelay relay;
    CoopRelayKeys keys;
    char room_id[COOP_RELAY_ROOM_ID + 1], relay_key[COOP_RELAY_KEY_MAX + 1];
    uint64_t tried;                 // when this try began
    unsigned refusals, broken;      // tries the server refused, and links to it that broke off
    int busy;                       // the last try that got an answer found the server busy
    int asked;                      // a creator's: it asked for the room, so that may be there and its name taken
    unsigned guesses;               // pair links begun that did not come up (yet),
    uint64_t guessed;               // and when the last one was begun

    Pair pair[COOP_MAX_PEERS];      // dtls, relay: [peer - 1]
    uint8_t secret[COOP_LINK_SECRET_MAX];
    uint64_t looked;                // when the transport's thread last looked after the pairs
    uint32_t link_sequence;         // atomic: of the LINK datagrams

    // The transport's thread only, and coop_tp_close once that has stopped.
    struct {
        int state;                  // OPENING, WAITING, MEMBER, ENDED
        uint8_t self, creator, roster, seating[COOP_MAX_PEERS];
        uint8_t told;               // of the roster, the members the game was told of: on dtls once the link is up
        uint8_t capacity;           // the room's seats, from the WELCOME
        uint8_t waits, waits_as[COOP_MAX_PEERS];    // relay, at the creator: the seats that wait for its word (a
                                                    // roster), and every seat's seating number
        uint16_t generation;
        uint64_t token, nonce, cookie;
        // Times, ms. `opened`: the join began. `heard`: the hub last sent something this game took. `hello` and
        // `alive`: this game last said them.
        uint64_t opened, heard, hello, alive;
        uint32_t sequence;          // of this game's CONTROL datagrams
    } net;

    PlatMutex lock;                 // the four below; held only to move an entry
    uint8_t end;                    // the reason once the room has ended, or 0. No queue entry, so none can lose it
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

static uint64_t hub_of(const CoopTp *tp) { return __atomic_load_n(&tp->hub, __ATOMIC_ACQUIRE); }

static int encrypted(const CoopTp *tp) { return tp->config.backend != COOP_TP_LOOPBACK; }   // it has pair links
static int relayed(const CoopTp *tp) { return tp->config.backend == COOP_TP_RELAY; }        // and its hub elsewhere

// ---- pairs: the links of the dtls and relay backends

// A link's datagram, on its way to the peer with a header for the hub in front.
static void pair_out(void *context, const uint8_t *datagram, size_t size) {
    Pair *p = context;
    uint8_t out[COOP_TP_DATAGRAM];
    CoopWireHeader h = {.version = COOP_WIRE_VERSION, .kind = COOP_WIRE_LINK, .src = p->self, .dst = p->peer,
                        .generation = p->generation, .parts = 1,
                        .sequence = __atomic_fetch_add(&p->tp->link_sequence, 1, __ATOMIC_RELAXED)};
    if (!coop_wire_put(&h, out)) return;
    memcpy(out + COOP_WIRE_HEADER, datagram, size);
    if (p->direct) plat_udp_send(p->tp->room_socket, p->direct, out, COOP_WIRE_HEADER + size);
    else plat_udp_send(p->tp->socket, hub_of(p->tp), out, COOP_WIRE_HEADER + size);
}

// The link's state, 0 when there is none.
static int pair_state(Pair *p) {
    plat_mutex_lock(&p->lock);
    int state = p->link ? coop_link_state(p->link) : 0;
    plat_mutex_unlock(&p->lock);
    return state;
}

// Sends bytes through the link; with `direct`, from the hub's socket to that address. 0 when the link is not up.
static int pair_send(Pair *p, const void *bytes, size_t size, uint64_t direct) {
    plat_mutex_lock(&p->lock);
    p->direct = direct;
    int ok = p->link && coop_link_send(p->link, bytes, size);
    p->direct = 0;
    plat_mutex_unlock(&p->lock);
    return ok;
}

static void pair_close(Pair *p) {
    plat_mutex_lock(&p->lock);
    coop_link_close(p->link);
    p->link = NULL;
    plat_mutex_unlock(&p->lock);
}

// Begins the link with `peer`, in place of the one there was. On relay there may be none for now (GUESSES): whoever
// looks after the pair finds it without a link and asks again. The transport's thread, as all that changes a pair.
static void pair_open(CoopTp *tp, unsigned peer, unsigned seating, uint64_t now) {
    Pair *p = &tp->pair[peer - 1];
    CoopLinkConfig c = {.self = tp->net.self, .peer = (uint8_t)peer, .creator = tp->net.creator,
                        .generation = tp->net.generation, .secret = tp->secret,
                        .secret_size = tp->config.secret_size, .send = pair_out, .random = plat_random, .context = p};
    plat_mutex_lock(&p->lock);
    coop_link_close(p->link);
    p->tp = tp, p->self = c.self, p->peer = c.peer, p->generation = c.generation;
    int wait = relayed(tp) && tp->guesses >= GUESSES && now - tp->guessed < GUESS_MS;
    p->link = wait ? NULL : coop_link_open(&c, now);    // NULL without memory too: tried again
    plat_mutex_unlock(&p->lock);
    if (relayed(tp) && !wait) tp->guesses++, tp->guessed = now;
    p->seating = (uint8_t)seating, p->was_up = 0, p->address = 0, p->decided = 0;
    p->opened = p->heard = now, p->spoke = 0;
}

// ---- the creator's hub, on its own thread

// What the hub sends. On dtls its control messages to a joiner whose link is up go through that link. Before that only
// what a game without a link has to hear goes out, openly.
static void room_send(void *context, uint64_t to, const uint8_t *datagram, size_t size) {
    CoopTp *tp = context;
    CoopWireHeader h;
    const uint8_t *body;
    size_t body_size;
    if (encrypted(tp) && to != tp->room.config.creator_address &&
        coop_wire_get(datagram, size, &h, &body, &body_size) && h.kind == COOP_WIRE_CONTROL) {
        for (unsigned k = 0; k < COOP_MAX_PEERS; k++) {
            const CoopHubSeat *seat = &tp->room.seat[k];
            if ((seat->state == COOP_HUB_SEAT_PROVISIONAL || seat->state == COOP_HUB_SEAT_SEATED) &&
                seat->address == to && pair_send(&tp->pair[k], datagram, size, to))
                return;
        }
        if (body[0] != COOP_HUB_WELCOME && body[0] != COOP_HUB_CHALLENGE && body[0] != COOP_HUB_FULL &&
            body[0] != COOP_HUB_END)
            return;
    }
    plat_udp_send(tp->room_socket, to, datagram, size);
}

// On dtls, whether the hub may read a datagram that came openly from the network. Control messages are between it and
// the creator's own game, which is on this computer; a joiner's come through its link. From a joiner without one it
// takes HELLO, unless that address has to wait, and the END of a game that gives up. Called with room_lock held.
static int room_takes(const CoopTp *tp, uint64_t from, const uint8_t *datagram, size_t size, uint64_t now) {
    CoopWireHeader h;
    const uint8_t *body;
    size_t body_size;
    if (!encrypted(tp) || from == tp->room.config.creator_address ||
        !coop_wire_get(datagram, size, &h, &body, &body_size) || h.kind != COOP_WIRE_CONTROL || !body_size)
        return 1;
    if (body[0] == COOP_HUB_HELLO) {
        for (unsigned i = 0; i < PENALTIES; i++)
            if (tp->penalty[i].times && tp->penalty[i].ip4 == (uint32_t)(from >> 16))
                return now >= tp->penalty[i].until;
        return 1;
    }
    for (unsigned k = 0; k < COOP_MAX_PEERS && body[0] == COOP_HUB_END; k++)
        if (tp->room.seat[k].state == COOP_HUB_SEAT_PROVISIONAL && tp->room.seat[k].address == from) return 1;
    return 0;
}

// A joiner from this address got its link up, or did not. Called with room_lock held.
static void judge(CoopTp *tp, uint64_t address, int up, uint64_t now) {
    uint32_t ip4 = (uint32_t)(address >> 16);
    unsigned known = PENALTIES, spare = 0;      // spare: a free entry, or the one whose time is over first
    for (unsigned i = 0; i < PENALTIES; i++) {
        if (tp->penalty[i].times && tp->penalty[i].ip4 == ip4) known = i;
        if (tp->penalty[spare].times &&
            (!tp->penalty[i].times || tp->penalty[i].until < tp->penalty[spare].until)) spare = i;
    }
    if (up) {
        if (known < PENALTIES) tp->penalty[known].times = 0;
        return;
    }
    if (known == PENALTIES) known = spare, tp->penalty[known].ip4 = ip4, tp->penalty[known].times = 0;
    tp->penalty[known].until = now + ((uint64_t)PENALTY_MS << tp->penalty[known].times);
    if (tp->penalty[known].times < PENALTY_DOUBLINGS) tp->penalty[known].times++;
}

static void room_main(void *arg) {
    CoopTp *tp = arg;
    uint8_t buf[COOP_TP_DATAGRAM + 1];
    uint64_t from = 0, ticked = plat_now_ms();
    while (!__atomic_load_n(&tp->room_stop, __ATOMIC_ACQUIRE)) {
        // A datagram longer than the buffer comes back as that length plus one, which the hub drops as oversize.
        int n = plat_udp_recv(tp->room_socket, &from, buf, COOP_TP_DATAGRAM, WAIT_MS);
        uint64_t now = plat_now_ms();
        if (n < 0) plat_sleep_ms(WAIT_MS);
        plat_mutex_lock(&tp->room_lock);
        if (n > 0 && room_takes(tp, from, buf, (size_t)n, now))
            coop_hub_receive(&tp->room, from, buf, (size_t)n, now);
        if (now - ticked >= HUB_TICK_MS) {
            coop_hub_tick(&tp->room, now);
            ticked = now;
        }
        plat_mutex_unlock(&tp->room_lock);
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
    e->type = (uint8_t)type, e->peer = e->creator = e->reason = e->capacity = 0, e->generation = 0, e->size = 0;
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
    if (relayed(tp)) {
        coop_relay_send(&tp->relay, out, n + rest_size);
        return;
    }
    // A joiner on dtls says it through its link, or not at all; only a game that gives up without one says END openly.
    if (encrypted(tp) && message != COOP_HUB_HELLO && tp->net.self != tp->net.creator &&
        (pair_send(&tp->pair[tp->net.creator - 1], out, n + rest_size, 0) || tp->net.state != WAITING ||
         message != COOP_HUB_END))
        return;
    plat_udp_send(tp->socket, hub_of(tp), out, n + rest_size);
    for (int i = 0; i < COOP_TP_ALSO && !tp->settled; i++)
        if (tp->config.also[i]) plat_udp_send(tp->socket, tp->config.also[i], out, n + rest_size);
}

// The room is over for this game. The end waits outside the queue, as the state and its reason: coop_tp_poll reports
// it once the queue is empty, so it comes after everything received before it and a full queue cannot lose it.
static void ended(CoopTp *tp, unsigned reason) {
    if (tp->net.state == ENDED) return;
    // An overrun is this game's own doing, and the hub still counts it a member: it is told, as when a game closes. So
    // is the hub of a game whose link was refused, in case the creator's end has not noticed.
    if ((tp->net.state == MEMBER && reason == COOP_TP_OVERRUN) || reason == COOP_HUB_REFUSED)
        say(tp, COOP_HUB_END, (uint8_t[]){COOP_HUB_LEFT}, 1);
    tp->net.state = ENDED;
    plat_mutex_lock(&tp->lock);
    tp->end = (uint8_t)reason;
    plat_mutex_unlock(&tp->lock);
}

// A room event for the next poll. When the queue holds nothing but room events it cannot be kept, and without it
// the game would know a room that does not exist: the room ends for this game instead.
static void event(CoopTp *tp, unsigned type, unsigned peer, unsigned reason) {
    if (tp->net.state == ENDED) return;
    plat_mutex_lock(&tp->lock);
    Entry *e = push(tp, type);
    if (e) {
        e->peer = (uint8_t)peer, e->reason = (uint8_t)reason;
        e->creator = tp->net.creator, e->generation = tp->net.generation, e->capacity = tp->net.capacity;
    }
    plat_mutex_unlock(&tp->lock);
    if (!e) ended(tp, COOP_TP_OVERRUN);
}

// Tells the game of the members it can exchange messages with and was not told of: on loopback every member, on dtls
// those whose link is up.
static void tell(CoopTp *tp) {
    for (unsigned k = 0; k < COOP_MAX_PEERS && tp->net.state == MEMBER; k++) {
        unsigned bit = 1u << k;
        if (k + 1 == tp->net.self || !(tp->net.roster & bit) || (tp->net.told & bit) ||
            (encrypted(tp) && pair_state(&tp->pair[k]) != COOP_LINK_UP))
            continue;
        tp->net.told |= (uint8_t)bit;
        event(tp, COOP_TP_PEER_JOINED, k + 1, 0);
    }
}

static void untell(CoopTp *tp, unsigned peer, unsigned reason) {
    unsigned bit = 1u << (peer - 1);
    if (!(tp->net.told & bit)) return;
    tp->net.told &= (uint8_t)~bit;
    event(tp, COOP_TP_PEER_LEFT, peer, reason);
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
static void membership(CoopTp *tp, unsigned roster, const uint8_t *seating, unsigned one, unsigned reason,
                       uint64_t now) {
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
            untell(tp, k + 1, told && one ? reason : 0);
            if (encrypted(tp)) pair_close(&tp->pair[k]);
        }
        if (is && !(tp->net.roster & bit)) {
            tp->net.roster |= (uint8_t)bit;
            tp->net.seating[k] = number;
            // the creator and a joiner have had their link since before the joiner was seated
            if (encrypted(tp) && k + 1 != tp->net.self && (!pair_state(&tp->pair[k]) || tp->pair[k].seating != number))
                pair_open(tp, k + 1, number, now);
            tell(tp);
        } else if (!is) {
            tp->net.seating[k] = number;
        }
    }
}

// 1 for a peer id that names a seat the roster has seated.
static int seated(unsigned roster, unsigned peer) {
    return peer >= 1 && peer <= COOP_MAX_PEERS && (roster >> (peer - 1) & 1);
}

// This game has its seat, and hears of it before it hears of the members that were there first.
static void seat_taken(CoopTp *tp, unsigned roster, const uint8_t *seatings, uint64_t now) {
    tp->net.state = MEMBER;
    tp->net.alive = tp->net.heard = now;
    tp->net.roster = (uint8_t)(1u << (tp->net.self - 1));
    tp->net.seating[tp->net.self - 1] = seatings[tp->net.self - 1];
    event(tp, COOP_TP_JOINED, tp->net.self, 0);
    membership(tp, roster, seatings, 0, 0, now);
}

// A CONTROL datagram from the hub. 1 when it was taken: a message this game acts on or could have acted on, for its
// nonce or its generation. Anything else is no word from this game's hub.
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
                   h->dst >= 1 && h->dst <= COOP_MAX_PEERS &&
                   // The creator is a member by the roster it carries, and so is this game, unless its seat waits for
                   // the link: the layers above index by both.
                   seated(body[COOP_HUB_WELCOME_ROSTER], body[COOP_HUB_WELCOME_CREATOR]) &&
                   (seated(body[COOP_HUB_WELCOME_ROSTER], h->dst) ||
                    (encrypted(tp) && h->dst != body[COOP_HUB_WELCOME_CREATOR])) &&
                   // Whoever opened the room at a relay is its creator, and nobody else.
                   (!relayed(tp) || (h->dst == body[COOP_HUB_WELCOME_CREATOR]) == !!tp->config.create)) {
            tp->net.self = h->dst, tp->net.creator = body[COOP_HUB_WELCOME_CREATOR];
            tp->net.generation = h->generation;     // a joiner learns the room's generation here
            tp->net.token = get64(body + COOP_HUB_WELCOME_TOKEN);
            tp->net.capacity = body[COOP_HUB_WELCOME_CAPACITY];
            if (!encrypted(tp) || tp->config.create) {
                seat_taken(tp, body[COOP_HUB_WELCOME_ROSTER], body + COOP_HUB_WELCOME_SEATINGS, now);
            } else if (tp->net.self == tp->net.creator) {
                return 0;                           // no hub says that
            } else {
                tp->net.state = WAITING;
                pair_open(tp, tp->net.creator, body[COOP_HUB_WELCOME_SEATINGS + tp->net.creator - 1], now);
            }
        } else {
            return 0;
        }
        return 1;
    }
    if (h->generation != tp->net.generation || (h->dst && h->dst != tp->net.self)) return 0;
    if (tp->net.state == WAITING) {
        // The seat is this game's once the answer to its ALIVE lists it: that has every seat's number.
        if (message == COOP_HUB_ALIVE && size == COOP_HUB_ALIVE_ANSWER_SIZE) {
            // On dtls it came through the link with the creator. A relay's word alone seats nobody: its hub could say
            // it of anyone, so that link has to be up too.
            if (seated(body[COOP_HUB_ALIVE_ROSTER], tp->net.self) &&
                (!relayed(tp) || pair_state(&tp->pair[tp->net.creator - 1]) == COOP_LINK_UP))
                seat_taken(tp, body[COOP_HUB_ALIVE_ROSTER], body + COOP_HUB_ALIVE_SEATINGS, now);
        } else if (message == COOP_HUB_PEER_JOINED && size == COOP_HUB_PEER_JOINED_SIZE) {
            say(tp, COOP_HUB_ALIVE, NULL, 0);
            tp->net.alive = now;
        }
        return 1;
    }
    if (message == COOP_HUB_ALIVE && size == COOP_HUB_ALIVE_ANSWER_SIZE) {
        membership(tp, body[COOP_HUB_ALIVE_ROSTER], body + COOP_HUB_ALIVE_SEATINGS, 0, 0, now);
        if (relayed(tp) && tp->config.create) {
            tp->net.waits = (uint8_t)(body[COOP_HUB_ALIVE_PROVISIONAL] & ~tp->net.roster);
            memcpy(tp->net.waits_as, body + COOP_HUB_ALIVE_SEATINGS, COOP_MAX_PEERS);
        }
    } else if (message == COOP_HUB_PEER_JOINED && size == COOP_HUB_PEER_JOINED_SIZE) {
        unsigned peer = body[COOP_HUB_PEER_JOINED_PEER];
        if (peer >= 1 && peer <= COOP_MAX_PEERS && body[COOP_HUB_PEER_JOINED_SEATED]) {
            tp->net.waits &= (uint8_t)~(1u << (peer - 1));
            membership(tp, tp->net.roster | 1u << (peer - 1), body + COOP_HUB_PEER_JOINED_SEATING, peer, 0,
                       now);
        } else if (relayed(tp) && tp->config.create && peer >= 1 && peer <= COOP_MAX_PEERS && peer != tp->net.self) {
            // A joiner whose seat waits for this game's word. Whoever had the seat before is gone.
            membership(tp, tp->net.roster & ~(1u << (peer - 1)), body + COOP_HUB_PEER_JOINED_SEATING, peer, 0, now);
            tp->net.waits |= (uint8_t)(1u << (peer - 1));
            tp->net.waits_as[peer - 1] = body[COOP_HUB_PEER_JOINED_SEATING];
        }
    } else if (message == COOP_HUB_PEER_LEFT && size == COOP_HUB_PEER_LEFT_SIZE) {
        unsigned peer = body[COOP_HUB_PEER_LEFT_PEER];
        if (peer >= 1 && peer <= COOP_MAX_PEERS && body[COOP_HUB_PEER_LEFT_SEATING] == tp->net.waits_as[peer - 1])
            tp->net.waits &= (uint8_t)~(1u << (peer - 1));
        // About the member this game knows in that seat, or a late notice about one before it.
        if (peer >= 1 && peer <= COOP_MAX_PEERS && body[COOP_HUB_PEER_LEFT_SEATING] == tp->net.seating[peer - 1])
            membership(tp, tp->net.roster & ~(1u << (peer - 1)), body + COOP_HUB_PEER_LEFT_SEATING, peer,
                       body[COOP_HUB_PEER_LEFT_REASON], now);
    } else {
        return 0;
    }
    return 1;
}

// The creator's side of the seats that wait for a link: begins the link of a joiner the hub gave one, and confirms the
// seat or takes it back as the link turns out.
static void look_after_seats(CoopTp *tp, uint64_t now) {
    plat_mutex_lock(&tp->room_lock);
    for (unsigned k = 0; k < COOP_MAX_PEERS; k++) {
        const CoopHubSeat *seat = &tp->room.seat[k];
        Pair *p = &tp->pair[k];
        int state = pair_state(p), same = p->seating == seat->seating;
        if (k + 1 == tp->net.self) continue;
        if (p->address && state != COOP_LINK_UP &&
            (state == COOP_LINK_REFUSED || !same || seat->state != COOP_HUB_SEAT_PROVISIONAL)) {
            // Another secret, or the joiner went or ran out of time before the link was up.
            judge(tp, p->address, 0, now);
            p->address = 0;
            if (same) coop_hub_refuse(&tp->room, k + 1, now);
        }
        if (seat->state == COOP_HUB_SEAT_PROVISIONAL) {
            if (!state || !same || (state == COOP_LINK_BROKEN && now - p->opened >= REOPEN_MS)) {
                pair_open(tp, k + 1, seat->seating, now);
                p->address = seat->address;
            } else if (state == COOP_LINK_UP) {
                judge(tp, seat->address, 1, now);
                p->address = 0;
                coop_hub_seat(&tp->room, k + 1, now);
            }
        } else if (seat->state != COOP_HUB_SEAT_SEATED) {
            pair_close(p);
        }
    }
    plat_mutex_unlock(&tp->room_lock);
}

// The same on relay, where the hub is elsewhere: which seats wait is what it last said, and what became of a link is
// repeated to it until it says something else of that seat. pair_open limits the guesses at the secret (judge is
// dtls's).
static void look_after_waiting(CoopTp *tp, uint64_t now) {
    for (unsigned k = 0; k < COOP_MAX_PEERS; k++) {
        Pair *p = &tp->pair[k];
        if (k + 1 == tp->net.self || tp->net.roster >> k & 1) continue;
        if (!(tp->net.waits >> k & 1)) {
            pair_close(p);
            continue;
        }
        int state = pair_state(p);
        if (!state || p->seating != tp->net.waits_as[k] ||
            (state == COOP_LINK_BROKEN && now - p->opened >= REOPEN_MS)) {
            pair_open(tp, k + 1, tp->net.waits_as[k], now);
        } else if ((state == COOP_LINK_UP || state == COOP_LINK_REFUSED) &&
                   (!p->decided || now - p->decided >= SEAT_MS)) {
            coop_relay_seat(&tp->relay, k + 1, p->seating, tp->net.generation, state == COOP_LINK_UP);
            p->decided = now;
        }
    }
}

// Looks after the links: repeats what was not answered, keeps each one alive, and begins again what failed or fell
// silent.
static void pairs_tick(CoopTp *tp, uint64_t now) {
    static const uint8_t alive[1] = {0};
    if (tp->net.state != WAITING && tp->net.state != MEMBER) return;
    tp->looked = now;
    for (unsigned k = 0; k < COOP_MAX_PEERS; k++) {
        Pair *p = &tp->pair[k];
        plat_mutex_lock(&p->lock);
        if (p->link) coop_link_tick(p->link, now);
        plat_mutex_unlock(&p->lock);
        int state = pair_state(p);
        if (state == COOP_LINK_UP) {
            if (!p->was_up) {
                p->was_up = 1, p->heard = now;
                if (tp->guesses) tp->guesses--;         // it had the secret: no guess
            }
            // One byte, no datagram: the ends of a link that carries nothing else still hear of each other.
            if (now - p->spoke >= tp->config.alive_ms) pair_send(p, alive, sizeof alive, 0), p->spoke = now;
        }
        if (tp->net.state == WAITING) {
            if (k + 1 != tp->net.creator) continue;
            if (state == COOP_LINK_REFUSED) {
                ended(tp, COOP_HUB_REFUSED);
                return;
            }
        } else if (!seated(tp->net.roster, k + 1) || k + 1 == tp->net.self) {
            continue;                                       // none, or one that look_after_seats decides about
        }
        int silent = state == COOP_LINK_UP && now - p->heard >= tp->config.loss_ms;
        if (silent) untell(tp, k + 1, COOP_HUB_LOST);
        if (silent || (state == COOP_LINK_CONNECTING && now - p->opened >= tp->config.loss_ms) ||
            ((!state || state >= COOP_LINK_REFUSED) && now - p->opened >= REOPEN_MS))
            pair_open(tp, k + 1, p->seating, now);
    }
    if (relayed(tp) && tp->config.create) look_after_waiting(tp, now);
    else if (tp->config.create) look_after_seats(tp, now);
    tell(tp);
}

static void keep(CoopTp *tp, const uint8_t *datagram, size_t size) {
    plat_mutex_lock(&tp->lock);
    Entry *e = push(tp, DATAGRAM);
    if (e) {
        e->size = (uint16_t)size;
        memcpy(e->bytes, datagram, size);
    }
    plat_mutex_unlock(&tp->lock);
}

// What a LINK datagram from `peer` held: a whole co-op datagram, which the link says is that member's, a control
// message between a joiner and the hub, or one byte that says the peer is there. 1 when it was taken.
static int came_through(CoopTp *tp, unsigned peer, const uint8_t *datagram, size_t size, uint64_t now) {
    CoopWireHeader h;
    const uint8_t *body;
    size_t body_size;
    tp->pair[peer - 1].heard = now;
    if (size == 1) return 1;
    if (!coop_wire_get(datagram, size, &h, &body, &body_size)) return 0;
    if (h.kind == COOP_WIRE_CONTROL) {
        if (relayed(tp)) return 0;          // the hub is no member's
        if (peer == tp->net.creator) return control(tp, &h, body, body_size, now);
        if (tp->net.self != tp->net.creator) return 0;
        // The hub knows the joiner by its address, and reads what came through the link as if it came from there.
        plat_mutex_lock(&tp->room_lock);
        if (tp->room.seat[peer - 1].seating == tp->pair[peer - 1].seating)
            coop_hub_receive(&tp->room, tp->room.seat[peer - 1].address, datagram, size, now);
        plat_mutex_unlock(&tp->room_lock);
        return 1;
    }
    if (tp->net.state != MEMBER || h.src != peer || h.generation != tp->net.generation ||
        !(tp->net.told >> (peer - 1) & 1) || (h.dst ? h.dst != tp->net.self : h.kind != COOP_WIRE_STATE))
        return 0;
    keep(tp, datagram, size);
    return 1;
}

// On dtls and relay, what came from the hub over the network, and from the hub beside the creator all but its control
// messages.
static void received_encrypted(CoopTp *tp, const CoopWireHeader *h, const uint8_t *body, size_t size, uint64_t now) {
    uint8_t inside[COOP_LINK_MESSAGE];
    if (h->kind == COOP_WIRE_CONTROL) {
        // Openly the hub says only what comes before a link. Once that is up, nothing said openly is taken. On relay it
        // says nothing openly.
        if (relayed(tp)) return;
        if (tp->net.state == OPENING || (tp->net.state == WAITING && size && body[0] == COOP_HUB_END &&
                                         pair_state(&tp->pair[tp->net.creator - 1]) != COOP_LINK_UP))
            control(tp, h, body, size, now);
        return;
    }
    if (h->kind != COOP_WIRE_LINK || (tp->net.state != WAITING && tp->net.state != MEMBER) || h->parts != 1 ||
        h->src < 1 || h->src > COOP_MAX_PEERS || h->dst != tp->net.self || h->generation != tp->net.generation)
        return;
    Pair *p = &tp->pair[h->src - 1];
    plat_mutex_lock(&p->lock);
    size_t n = p->link ? coop_link_receive(p->link, body, size, now, inside) : 0;
    plat_mutex_unlock(&p->lock);
    // Each step of a link that is coming up may be the last one: the seat is confirmed, and the game told, at once.
    if (!p->was_up) pairs_tick(tp, now);
    // On relay only the server's own link counts as hearing from the hub (received_from_relay): without it a member
    // still gets what the others send, but no word of who joins or leaves.
    if (n && came_through(tp, h->src, inside, n, now) && !relayed(tp)) tp->net.heard = now;
}

// A joiner that was given several addresses heard from one of them. The first that answers its HELLO, which the nonce
// shows, is the hub's from here on.
static int settles(CoopTp *tp, uint64_t from, const uint8_t *datagram, size_t size) {
    CoopWireHeader h;
    const uint8_t *body;
    size_t body_size;
    int known = from == hub_of(tp);
    for (int i = 0; i < COOP_TP_ALSO; i++) known |= tp->config.also[i] && from == tp->config.also[i];
    if (!known || !coop_wire_get(datagram, size, &h, &body, &body_size) || h.kind != COOP_WIRE_CONTROL) return 0;
    int at = body_size == COOP_HUB_CHALLENGE_SIZE && body[0] == COOP_HUB_CHALLENGE ? COOP_HUB_CHALLENGE_NONCE
             : body_size == COOP_HUB_WELCOME_SIZE && body[0] == COOP_HUB_WELCOME   ? COOP_HUB_WELCOME_NONCE
             : body_size == COOP_HUB_FULL_SIZE && body[0] == COOP_HUB_FULL         ? COOP_HUB_FULL_NONCE
                                                                                   : 0;
    if (!at || get64(body + at) != tp->net.nonce) return 0;
    __atomic_store_n(&tp->hub, from, __ATOMIC_RELEASE);
    tp->settled = 1;
    return 1;
}

// ---- relay: the link with the server

static void relay_out(void *context, const uint8_t *datagram, size_t size) {
    CoopTp *tp = context;
    plat_udp_send(tp->socket, hub_of(tp), datagram, size);
}

static void relay_try(CoopTp *tp, uint64_t now) {
    CoopRelayConfig c = {.keys = &tp->keys, .key = tp->config.create ? tp->relay_key : NULL,
                         .capacity = tp->config.capacity, .generation = tp->config.generation, .nonce = tp->net.nonce,
                         .send = relay_out, .random = plat_random, .context = tp};
    tp->tried = now;
    if (!coop_relay_begin(&tp->relay, &c, now)) ended(tp, COOP_TP_NO_ANSWER);
}

// Another try from another port: at the old one the server may still hold what is left of the try before, and somebody
// on the way knows it. Only while this game has no seat: the game's thread sends nothing before it has one, so nothing
// else uses the socket.
static void relay_again(CoopTp *tp, uint64_t now) {
    PlatUdp *other = plat_udp_open((uint32_t)(hub_of(tp) >> 16) == PLAT_UDP_LOCALHOST ? PLAT_UDP_LOCALHOST : 0, 0,
                                   COOP_TP_SOCKET_BUFFER);
    if (other) plat_udp_close(tp->socket), tp->socket = other;
    relay_try(tp, now);
}

static void relay_tick(CoopTp *tp, uint64_t now) {
    if (tp->net.state == ENDED) return;
    coop_relay_tick(&tp->relay, now);
    int state = tp->relay.state;
    if (state == COOP_RELAY_OPENING) tp->asked = 1;
    if (state >= COOP_RELAY_LINKING && state <= COOP_RELAY_UP) tp->busy = 0;
    if (tp->net.state != OPENING) return;       // a member whose link is gone hears nothing: NO_ANSWER
    if (state == COOP_RELAY_DENIED) {
        unsigned reason = tp->relay.reason;
        if (reason == COOP_RELAY_BUSY) {
            tp->busy = 1;       // the answer, if the time runs out (transport_main)
            tp->asked = 0;      // said to an OPEN, it means there is no room
            if (now - tp->tried >= BUSY_MS) relay_again(tp, now);
        } else {
            int none = reason == COOP_RELAY_NO_ROOM && !tp->config.create;
            ended(tp, reason == COOP_RELAY_NO_SPACE ? COOP_TP_RELAY_BUSY : none ? COOP_TP_NO_ROOM : COOP_TP_RELAY_NO);
        }
    } else if (state == COOP_RELAY_REFUSED) {
        if (++tp->refusals >= REFUSALS) ended(tp, tp->config.create ? COOP_TP_RELAY_KEY : COOP_HUB_REFUSED);
        else relay_again(tp, now);
    } else if (state == COOP_RELAY_BROKEN) {
        if (tp->asked) {
            ended(tp, COOP_TP_NO_ANSWER);
            return;
        }
        if (now - tp->tried < (uint64_t)REOPEN_MS << tp->broken) return;
        if (tp->broken < BROKEN_DOUBLINGS) tp->broken++;
        relay_again(tp, now);
    } else if (now - tp->tried >= tp->config.loss_ms && !tp->asked) {
        relay_again(tp, now);
    }
}

static void received_from_relay(CoopTp *tp, const uint8_t *body, size_t size, uint64_t now) {
    uint8_t inside[COOP_LINK_MESSAGE];
    CoopWireHeader h;
    const uint8_t *said;
    size_t said_size, n = coop_relay_receive(&tp->relay, body, size, now, inside);
    if (n && coop_wire_get(inside, n, &h, &said, &said_size) && control(tp, &h, said, said_size, now)) {
        tp->net.heard = now;
        pairs_tick(tp, now);        // a seat that waits has its link before the joiner's first step arrives
    }
    relay_tick(tp, now);
}

static void received(CoopTp *tp, const uint8_t *datagram, size_t size, uint64_t now) {
    CoopWireHeader h;
    const uint8_t *body;
    size_t body_size;
    if (size > COOP_TP_DATAGRAM || !coop_wire_get(datagram, size, &h, &body, &body_size)) return;
    // Only what is taken counts as hearing from the hub. Another room's hub on the same port answers a member of
    // the room before it too, and that must not keep the old room alive for this game.
    if (relayed(tp) && h.kind == COOP_WIRE_LINK && !h.src && !h.dst) {
        if (h.parts == 1 && tp->net.state != ENDED) received_from_relay(tp, body, body_size, now);
        return;
    }
    if (encrypted(tp) && (relayed(tp) || !tp->config.create || h.kind != COOP_WIRE_CONTROL)) {
        received_encrypted(tp, &h, body, body_size, now);
        return;
    }
    if (h.kind == COOP_WIRE_CONTROL) {
        if (control(tp, &h, body, body_size, now)) tp->net.heard = now;
        // When the hub gave a joiner a seat that waits, its link begins before the joiner's first step arrives.
        if (encrypted(tp)) pairs_tick(tp, now);
        return;
    }
    // What the hub forwards: from a member this game knows, in this generation, to this game or (STATE) to all.
    // On loopback the sender is the header's src: the hub checked it against the address it came from.
    if (tp->net.state != MEMBER || h.generation != tp->net.generation || h.src < 1 || h.src > COOP_MAX_PEERS ||
        h.src == tp->net.self || !(tp->net.roster >> (h.src - 1) & 1) ||
        (h.dst ? h.dst != tp->net.self : h.kind != COOP_WIRE_STATE))
        return;
    tp->net.heard = now;
    keep(tp, datagram, size);
}

static void transport_main(void *arg) {
    CoopTp *tp = arg;
    uint8_t buf[COOP_TP_DATAGRAM + 1];
    uint64_t from = 0;
    if (relayed(tp)) {
        // Here and not in coop_tp_open: it takes some frames' time.
        int ok = coop_relay_keys(tp->room_id, &tp->keys);
        tp->net.opened = tp->net.heard = plat_now_ms();
        if (ok) relay_try(tp, tp->net.opened);
        else ended(tp, COOP_TP_NO_ANSWER);
    }
    while (!__atomic_load_n(&tp->stop, __ATOMIC_ACQUIRE)) {
        int n = plat_udp_recv(tp->socket, &from, buf, COOP_TP_DATAGRAM, WAIT_MS);
        uint64_t now = plat_now_ms();
        if (n < 0) plat_sleep_ms(WAIT_MS);
        // only the hub talks to a transport
        if (n > 0 && (tp->settled ? from == hub_of(tp) : settles(tp, from, buf, (size_t)n)))
            received(tp, buf, (size_t)n, now);
        // A join has loss_ms from its beginning, whatever the hub said meanwhile (a CHALLENGE each time and never a
        // seat). A member has it from the last word of its hub. At a relay a join has time for a second try, still less
        // than the 20 s after which the game's own screen gives up (docs/sim-online/coop.md, "The handlers").
        uint64_t since = tp->net.state == MEMBER ? tp->net.heard : tp->net.opened;
        uint64_t most = relayed(tp) && tp->net.state != MEMBER ? tp->config.loss_ms * 9ull / 5 : tp->config.loss_ms;
        if (tp->net.state != ENDED && now - since >= most) {
            ended(tp, tp->busy && tp->net.state == OPENING ? COOP_TP_RELAY_BUSY : COOP_TP_NO_ANSWER);
        } else if (tp->net.state == OPENING && (!relayed(tp) || tp->relay.state == COOP_RELAY_UP) &&
                   now - tp->net.hello >= HELLO_MS) {     // the first one at a relay goes out as soon as it can
            say_hello(tp, now);
        } else if (tp->net.state == MEMBER && now - tp->net.alive >= tp->config.alive_ms) {
            say(tp, COOP_HUB_ALIVE, NULL, 0);
            tp->net.alive = now;
        } else if (tp->net.state == WAITING && now - tp->net.alive >= HELLO_MS) {
            say(tp, COOP_HUB_ALIVE, NULL, 0);       // goes out once the link is up; the answer shows the seat
            tp->net.alive = now;
        }
        if (relayed(tp)) relay_tick(tp, now);
        if (encrypted(tp) && now - tp->looked >= WAIT_MS) pairs_tick(tp, now);
    }
}

// ---- the game's side

CoopTp *coop_tp_open(const CoopTpConfig *config) {
    uint64_t probe;
    int dtls = config->backend == COOP_TP_DTLS, relay = config->backend == COOP_TP_RELAY;
    int hub = config->create && !relay;         // this game runs the hub
    if ((!dtls && !relay && config->backend != COOP_TP_LOOPBACK) || (!hub && !config->port) ||
        ((dtls || relay) && (!config->secret || !config->secret_size || config->secret_size > COOP_LINK_SECRET_MAX ||
                             (!hub && !config->ip4))) || !plat_random(&probe, sizeof probe))
        return NULL;
    if (relay && (!config->room_id || strlen(config->room_id) != COOP_RELAY_ROOM_ID ||
                  (config->create && (!coop_relay_key_ok(config->relay_key) || config->capacity < 2 ||
                                      config->capacity > COOP_MAX_PEERS))))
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
    if (dtls || relay) memcpy(tp->secret, config->secret, config->secret_size);
    if (relay) memcpy(tp->room_id, config->room_id, COOP_RELAY_ROOM_ID);
    if (relay && config->create) memcpy(tp->relay_key, config->relay_key, strlen(config->relay_key));
    if (relay && !config->generation_set) tp->config.generation = (uint16_t)random64(NULL);
    tp->config.secret = NULL, tp->config.room_id = tp->config.relay_key = NULL;     // the caller's
    // This game's own socket. That of a game with the hub beside it talks only to that; any other reaches the network,
    // unless the hub is on this computer.
    uint32_t hub_ip4 = (dtls || relay) && config->ip4 ? config->ip4 : PLAT_UDP_LOCALHOST;
    uint32_t own_ip4 = hub || hub_ip4 == PLAT_UDP_LOCALHOST ? hub_ip4 : 0;
    tp->settled = 1;
    for (int i = 0; i < COOP_TP_ALSO; i++) {
        if (!dtls || config->create) tp->config.also[i] = 0;
        if (tp->config.also[i]) own_ip4 = 0, tp->settled = 0;
    }
    tp->socket = plat_udp_open(own_ip4, 0, COOP_TP_SOCKET_BUFFER);
    uint64_t now = plat_now_ms();
    tp->net.nonce = random64(NULL);
    tp->net.opened = tp->net.heard = now;
    int ok = tp->queue && tp->join && tp->socket;
    if (ok && hub) {
        // The room is opened for this game's own socket and nonce before the hub hears anyone: whatever arrives
        // first, this game is the creator.
        CoopHubConfig room = {.capacity = config->capacity, .datagram_max = COOP_TP_DATAGRAM,
                              .generation = config->generation_set ? config->generation : (uint16_t)random64(NULL),
                              .loss_ms = tp->config.loss_ms, .hold_ms = tp->config.hold_ms,
                              .challenge = (uint8_t)dtls, .confirm_seats = (uint8_t)dtls,
                              .host_mask = dtls ? ~(uint64_t)0xffff : 0,   // plat_udp_address: IPv4 above the port
                              .seat_ms = tp->config.loss_ms,
                              .creator_address = plat_udp_address(own_ip4, plat_udp_port(tp->socket)),
                              .creator_nonce = tp->net.nonce, .send = room_send, .context = tp, .token = random64};
        tp->room_socket = plat_udp_open(dtls ? config->ip4 : PLAT_UDP_LOCALHOST, config->port, COOP_TP_SOCKET_BUFFER);
        ok = tp->room_socket && coop_hub_open(&tp->room, &room, now);
        if (ok) tp->room_thread = plat_thread_new(room_main, tp, "coop hub");
        ok = ok && tp->room_thread;
    }
    if (ok) {
        tp->hub = plat_udp_address(hub_ip4, hub ? plat_udp_port(tp->room_socket) : config->port);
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
        if ((tp->net.state == MEMBER || tp->net.state == WAITING) && !tp->room_thread)
            say(tp, COOP_HUB_END, (uint8_t[]){COOP_HUB_LEFT}, 1);
    }
    if (tp->room_thread) {
        __atomic_store_n(&tp->room_stop, 1, __ATOMIC_RELEASE);
        plat_thread_join(tp->room_thread);
    }
    for (unsigned k = 0; k < COOP_MAX_PEERS; k++) pair_close(&tp->pair[k]);
    coop_relay_close(&tp->relay);
    mbedtls_platform_zeroize(tp->secret, sizeof tp->secret);
    mbedtls_platform_zeroize(&tp->keys, sizeof tp->keys);
    mbedtls_platform_zeroize(tp->room_id, sizeof tp->room_id);
    mbedtls_platform_zeroize(tp->relay_key, sizeof tp->relay_key);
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
    return plat_udp_send(tp->socket, hub_of(tp), datagram, size);
}

static int emit_encrypted(void *context, const uint8_t *datagram, size_t size) {
    return pair_send(context, datagram, size, 0);
}

int coop_tp_send(CoopTp *tp, unsigned dst, unsigned kind, const void *bytes, size_t size) {
    if (!tp->game.self || tp->game.ended || (dst ? !member(tp, dst) : kind != COOP_WIRE_STATE) ||
        (kind != COOP_WIRE_CARRIER && kind != COOP_WIRE_STATE && kind != COOP_WIRE_LINK))
        return 0;
    // One sequence and one split id per destination, "to all" being one of its own (wire.md, "Counting").
    CoopWireHeader h = {.version = COOP_WIRE_VERSION, .kind = (uint8_t)kind, .src = tp->game.self, .dst = (uint8_t)dst,
                        .generation = tp->game.generation, .sequence = tp->game.sequence[dst],
                        .split_id = tp->game.split[dst]};
    unsigned parts = 1;
    if (!encrypted(tp)) {
        parts = coop_wire_split(&h, bytes, size, COOP_TP_DATAGRAM, emit, tp, &tp->game.sequence[dst]);
    } else {
        // No key is shared by all: a message to all goes through each member's link, as the same datagrams. A member
        // whose link is being opened again is left out of it, as a game not yet seated is: a message to all counts as
        // sent when every link that is up took it (transport.md, "The `dtls` backend").
        uint32_t used = 0, next;
        int failed = size > COOP_WIRE_MESSAGE_MAX;   // refused whole, as coop_wire_split refuses it
        for (unsigned peer = 1; peer <= COOP_MAX_PEERS && size <= COOP_WIRE_MESSAGE_MAX; peer++) {
            if (dst ? peer != dst : !member(tp, peer) || pair_state(&tp->pair[peer - 1]) != COOP_LINK_UP) continue;
            parts = coop_wire_split(&h, bytes, size, COOP_LINK_MESSAGE, emit_encrypted, &tp->pair[peer - 1], &next);
            if (!parts) failed = 1;
            if (next - h.sequence > used) used = next - h.sequence;
        }
        tp->game.sequence[dst] += used;
        if (failed) parts = 0;
    }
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
        } else if (!tp->game.ended) {
            end = tp->end;                          // the transport's thread queues nothing after the end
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
        CoopTpEvent out = {.type = e.type, .peer = e.peer, .creator = e.creator, .reason = e.reason,
                           .capacity = e.capacity};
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
unsigned coop_tp_port(const CoopTp *tp) { return (unsigned)(hub_of(tp) & 0xffff); }

uint64_t coop_tp_overflowed(const CoopTp *tp) {
    CoopTp *t = (CoopTp *)tp;
    plat_mutex_lock(&t->lock);
    uint64_t n = t->overflowed;
    plat_mutex_unlock(&t->lock);
    return n;
}
