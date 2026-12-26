// A game's end of its connection to a co-op relay (coop_relay.h, docs/sim-online/relay.md).
#include "coop_relay.h"

#include <string.h>

#include "mbedtls/platform_util.h"
#include "mbedtls/sha256.h"

// The first byte after the header of the relay's own datagrams. A DTLS record begins with 20 to 23.
enum { ASK = 1, CHALLENGE, GO, NO, OPEN, OPENED, SEAT, RECORD_FIRST = 20, RECORD_LAST = 23 };
enum { SERVICE_JOIN = 1, SERVICE_CREATE };  // what a link is for. It is the generation in the link's password
enum { THE_RELAY = 1, THE_GAME = 2 };       // the two ends of a link to the relay

// Where the fields are and the messages' lengths. Numbers are little-endian.
enum {
    NONCE = 1,                              // in all the relay's answers
    ASK_SERVICE = 1, ASK_NONCE = 2, ASK_COOKIE = 10, ASK_NAME = 18, ASK_SIZE = 34,
    CHALLENGE_COOKIE = 9, CHALLENGE_SIZE = 17,
    GO_SIZE = 9, OPENED_SIZE = 9,
    NO_REASON = 9, NO_SIZE = 10,
    OPEN_CAPACITY = 1, OPEN_GENERATION = 2, OPEN_NONCE = 4, OPEN_NAME = 12, OPEN_SECRET = 28, OPEN_SIZE = 60,
    SEAT_PEER = 1, SEAT_SEATING = 2, SEAT_GENERATION = 3, SEAT_YES = 5, SEAT_SIZE = 6,
};
_Static_assert(OPEN_SECRET + COOP_RELAY_SECRET == OPEN_SIZE && ASK_NAME + COOP_RELAY_NAME == ASK_SIZE,
               "the last fields");

// What ends a try comes openly, so anybody on the way can say it. It counts when nothing better came for DOUBT_MS.
enum { REPEAT_MS = 500, DOUBT_MS = 1000, ROUNDS = 100000 };

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8); }
static void put64(uint8_t *p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i));
}
static uint64_t get64(const uint8_t *p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v |= (uint64_t)p[i] << (8 * i);
    return v;
}

// ---- the keys

// HMAC-SHA-256 with a key whose two halves are begun: the hash of `in` goes through the outer one. 1 on success.
static int hmac(const mbedtls_sha256_context half[2], const uint8_t *in, size_t n, uint8_t out[32]) {
    int bad = 0;
    for (int i = 0; i < 2; i++) {
        mbedtls_sha256_context c;
        mbedtls_sha256_init(&c);
        mbedtls_sha256_clone(&c, &half[i]);
        bad |= mbedtls_sha256_update(&c, i ? out : in, i ? 32 : n) || mbedtls_sha256_finish(&c, out);
        mbedtls_sha256_free(&c);
    }
    return !bad;
}

// PBKDF2 (RFC 8018) with HMAC-SHA-256 and one block of output, then a hash for each of the two values.
int coop_relay_keys(const char *room_id, CoopRelayKeys *out) {
    static const char salt[] = "xcx co-op relay room 1";
    mbedtls_sha256_context half[2];
    uint8_t text[sizeof salt - 1 + 4] = {0}, u[32], slow[33];
    int ok = 1;
    memset(out, 0, sizeof *out);
    if (strlen(room_id) != COOP_RELAY_ROOM_ID) return 0;
    for (int i = 0; i < 2; i++) {
        uint8_t pad[64];
        memset(pad, i ? 0x5c : 0x36, sizeof pad);
        for (int k = 0; k < COOP_RELAY_ROOM_ID; k++) pad[k] ^= (uint8_t)room_id[k];
        mbedtls_sha256_init(&half[i]);
        ok &= !mbedtls_sha256_starts(&half[i], 0) && !mbedtls_sha256_update(&half[i], pad, sizeof pad);
        mbedtls_platform_zeroize(pad, sizeof pad);
    }
    memcpy(text, salt, sizeof salt - 1), text[sizeof text - 1] = 1;     // the salt, and the block's number
    ok = ok && hmac(half, text, sizeof text, u);
    memcpy(slow, u, 32);
    for (int round = 1; ok && round < ROUNDS; round++) {
        ok = hmac(half, u, 32, u);
        for (int k = 0; k < 32; k++) slow[k] ^= u[k];
    }
    slow[32] = 1, ok = ok && !mbedtls_sha256(slow, sizeof slow, u, 0), memcpy(out->name, u, COOP_RELAY_NAME);
    slow[32] = 2, ok = ok && !mbedtls_sha256(slow, sizeof slow, out->secret, 0);
    mbedtls_sha256_free(&half[0]), mbedtls_sha256_free(&half[1]);
    mbedtls_platform_zeroize(slow, sizeof slow), mbedtls_platform_zeroize(u, sizeof u);
    return ok;
}

int coop_relay_key_ok(const char *key) {
    size_t n = key ? strlen(key) : 0;
    return n >= COOP_RELAY_KEY_MIN && n <= COOP_RELAY_KEY_MAX;
}

// The secret of a link that opens a room, made from the server's key. The room is new, so the relay has none for it.
static int open_secret(const char *key, uint8_t secret[COOP_RELAY_SECRET]) {
    static const char label[] = "xcx co-op relay open 1";
    uint8_t text[sizeof label + COOP_RELAY_KEY_MAX];
    size_t n = strlen(key);
    memcpy(text, label, sizeof label);
    memcpy(text + sizeof label, key, n);
    int bad = mbedtls_sha256(text, sizeof label + n, secret, 0);
    mbedtls_platform_zeroize(text, sizeof text);
    return !bad;
}

// ---- what goes out

// The header of what is between the game and the relay alone: no hub takes such a datagram and no game sends one on.
static size_t frame(CoopRelay *relay, const uint8_t *body, size_t size, uint8_t *out) {
    CoopWireHeader h = {.version = COOP_WIRE_VERSION, .kind = COOP_WIRE_LINK, .parts = 1,
                        .sequence = relay->sequence++};
    if (!coop_wire_put(&h, out)) return 0;
    memcpy(out + COOP_WIRE_HEADER, body, size);
    return COOP_WIRE_HEADER + size;
}

// A datagram of the link, and what is said before there is one: openly.
static void out_openly(void *context, const uint8_t *body, size_t size) {
    CoopRelay *relay = context;
    uint8_t out[COOP_WIRE_HEADER + COOP_LINK_DATAGRAM];
    size_t n = frame(relay, body, size, out);
    if (n) relay->config.send(relay->config.context, out, n);
}

static int inside(CoopRelay *relay, const uint8_t *body, size_t size) {
    uint8_t out[COOP_WIRE_HEADER + OPEN_SIZE];
    size_t n = frame(relay, body, size, out);
    int ok = n && coop_link_send(relay->link, out, n);
    mbedtls_platform_zeroize(out, sizeof out);
    return ok;
}

static void ask(CoopRelay *relay, uint64_t now) {
    uint8_t body[ASK_SIZE] = {ASK, relay->config.key ? SERVICE_CREATE : SERVICE_JOIN};
    put64(body + ASK_NONCE, relay->nonce);
    put64(body + ASK_COOKIE, relay->cookie);
    if (!relay->config.key) memcpy(body + ASK_NAME, relay->config.keys->name, COOP_RELAY_NAME);
    relay->said = now;
    out_openly(relay, body, sizeof body);
}

static void ask_to_open(CoopRelay *relay, uint64_t now) {
    uint8_t body[OPEN_SIZE] = {OPEN, relay->config.capacity};
    put16(body + OPEN_GENERATION, relay->config.generation);
    put64(body + OPEN_NONCE, relay->config.nonce);
    memcpy(body + OPEN_NAME, relay->config.keys->name, COOP_RELAY_NAME);
    memcpy(body + OPEN_SECRET, relay->config.keys->secret, COOP_RELAY_SECRET);
    relay->said = now;
    inside(relay, body, sizeof body);
    mbedtls_platform_zeroize(body, sizeof body);
}

int coop_relay_send(CoopRelay *relay, const uint8_t *datagram, size_t size) {
    return relay->state == COOP_RELAY_UP && coop_link_send(relay->link, datagram, size);
}

int coop_relay_seat(CoopRelay *relay, unsigned peer, unsigned seating, uint16_t generation, int yes) {
    uint8_t body[SEAT_SIZE] = {SEAT, (uint8_t)peer, (uint8_t)seating};
    put16(body + SEAT_GENERATION, generation);
    body[SEAT_YES] = yes != 0;
    return relay->state == COOP_RELAY_UP && inside(relay, body, sizeof body);
}

// ----

int coop_relay_begin(CoopRelay *relay, const CoopRelayConfig *config, uint64_t now_ms) {
    coop_relay_close(relay);
    relay->config = *config;
    if (!config->random(&relay->nonce, sizeof relay->nonce)) return 0;
    relay->state = COOP_RELAY_ASKING;
    ask(relay, now_ms);
    return 1;
}

void coop_relay_close(CoopRelay *relay) {
    coop_link_close(relay->link);
    memset(relay, 0, sizeof *relay);
}

// The relay is ready for the link: this end calls.
static void go(CoopRelay *relay, uint64_t now) {
    uint8_t secret[COOP_RELAY_SECRET];
    CoopLinkConfig c = {.self = THE_GAME, .peer = THE_RELAY, .creator = THE_RELAY,
                        .generation = relay->config.key ? SERVICE_CREATE : SERVICE_JOIN, .secret = secret,
                        .secret_size = sizeof secret, .send = out_openly, .random = relay->config.random,
                        .context = relay};
    int ok = 1;
    if (relay->config.key) ok = open_secret(relay->config.key, secret);
    else memcpy(secret, relay->config.keys->secret, sizeof secret);
    relay->link = ok ? coop_link_open(&c, now) : NULL;
    mbedtls_platform_zeroize(secret, sizeof secret);
    relay->state = relay->link ? COOP_RELAY_LINKING : COOP_RELAY_BROKEN;
    relay->said = now;
    if (relay->link) coop_link_tick(relay->link, now);
}

static void look_at_link(CoopRelay *relay, uint64_t now) {
    int state = relay->link ? coop_link_state(relay->link) : 0;
    if (relay->state == COOP_RELAY_LINKING && state == COOP_LINK_UP) {
        relay->state = relay->config.key ? COOP_RELAY_OPENING : COOP_RELAY_UP;
        if (relay->config.key) ask_to_open(relay, now);
    } else if (relay->state >= COOP_RELAY_LINKING && relay->state <= COOP_RELAY_UP && state >= COOP_LINK_REFUSED) {
        relay->state = state == COOP_LINK_REFUSED ? COOP_RELAY_REFUSED : COOP_RELAY_BROKEN;
    }
}

static int no_link_yet(const CoopRelay *relay) {
    return relay->state == COOP_RELAY_ASKING || relay->state == COOP_RELAY_LINKING;
}

void coop_relay_tick(CoopRelay *relay, uint64_t now_ms) {
    if (relay->link) coop_link_tick(relay->link, now_ms);
    look_at_link(relay, now_ms);
    if (no_link_yet(relay)) {
        if (relay->no_at && now_ms - relay->no_at >= DOUBT_MS) relay->state = COOP_RELAY_DENIED;
        else if (relay->alert_at && now_ms - relay->alert_at >= DOUBT_MS) relay->state = COOP_RELAY_REFUSED;
    }
    if (now_ms - relay->said < REPEAT_MS) return;
    // It asks on while the link is coming up: when the GO was somebody else's, the relay has no link for it yet. When
    // it was the relay's, the answer is another GO.
    if (no_link_yet(relay)) ask(relay, now_ms);
    else if (relay->state == COOP_RELAY_OPENING) ask_to_open(relay, now_ms);
}

static void denied(CoopRelay *relay, unsigned reason) { relay->state = COOP_RELAY_DENIED, relay->reason = reason; }

// Whether one of the records is an alert from before the encryption (epoch 0). With one the relay does say that the
// secrets differ, but so can anybody, and Mbed TLS ends the link at once.
static int open_alert(const uint8_t *p, size_t size) {
    enum { HEADER = 13, ALERT = 21 };
    while (size >= HEADER) {
        size_t n = HEADER + ((size_t)p[11] << 8 | p[12]);
        if (p[0] == ALERT && !p[3] && !p[4]) return 1;
        if (n > size) return 0;
        p += n, size -= n;
    }
    return 0;
}

size_t coop_relay_receive(CoopRelay *relay, const uint8_t *body, size_t size, uint64_t now_ms,
                          uint8_t out[COOP_LINK_MESSAGE]) {
    CoopWireHeader h;
    const uint8_t *said;
    size_t said_size;
    if (!size) return 0;
    if (body[0] < RECORD_FIRST || body[0] > RECORD_LAST) {
        // Openly the relay says only what comes before a link, and only to the nonce of this try.
        if (!no_link_yet(relay) || size < NONCE + 8 || get64(body + NONCE) != relay->nonce) return 0;
        if (body[0] == CHALLENGE && size == CHALLENGE_SIZE) {
            uint64_t cookie = get64(body + CHALLENGE_COOKIE);
            // The same one again is the answer to an ASK from before this game had it.
            if (cookie != relay->cookie) relay->cookie = cookie, ask(relay, now_ms);
        } else if (body[0] == GO && size == GO_SIZE) {
            relay->no_at = 0;
            if (relay->state == COOP_RELAY_ASKING) go(relay, now_ms);
        } else if (body[0] == NO && size == NO_SIZE && !relay->no_at) {
            relay->no_at = now_ms, relay->reason = body[NO_REASON];
        }
        return 0;
    }
    if (open_alert(body, size)) {
        if (relay->state == COOP_RELAY_LINKING && !relay->alert_at) relay->alert_at = now_ms;
        return 0;
    }
    size_t n = relay->link ? coop_link_receive(relay->link, body, size, now_ms, out) : 0;
    look_at_link(relay, now_ms);
    if (!n || !coop_wire_get(out, n, &h, &said, &said_size) || h.src || !said_size) return 0;
    if (h.kind == COOP_WIRE_CONTROL) return relay->state == COOP_RELAY_UP ? n : 0;
    if (h.kind != COOP_WIRE_LINK || said_size < NONCE + 8) return 0;
    if (relay->state == COOP_RELAY_UP && said[0] == NO && said_size == NO_SIZE && get64(said + NONCE) == relay->nonce) {
        denied(relay, said[NO_REASON]);     // the room it waited for did not open again
        return 0;
    }
    if (relay->state != COOP_RELAY_OPENING || get64(said + NONCE) != relay->config.nonce) return 0;
    if (said[0] == OPENED && said_size == OPENED_SIZE) relay->state = COOP_RELAY_UP;
    else if (said[0] == NO && said_size == NO_SIZE) denied(relay, said[NO_REASON]);
    return 0;
}
