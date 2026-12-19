// The co-op provider and the game adapter (runtime/coop_game.c, coop_provider.c, coop_topic.c, coop_start.c,
// coop_players.c, coop_guest.c; docs/sim-online/provider.md and players.md) with the game and the add-on around them
// replaced by this file: the game's functions the adapter calls are small stand-ins that keep the game's objects the
// way the adapter reads them, and the other members of the room are status messages and packets this file hands in.
// So each case says what the game was told and what left for which station, with up to four players.
// tests/coop_game_test.py builds it. No game files.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#include "../runtime/coop_game.c"
#include "../runtime/coop_provider.c"

static int failures, checks;
#define CHECK(cond, ...)                                                                                              \
    do {                                                                                                              \
        checks++;                                                                                                     \
        if (!(cond)) {                                                                                                \
            failures++;                                                                                               \
            printf("FAIL line %d: ", __LINE__);                                                                       \
            printf(__VA_ARGS__);                                                                                      \
            printf("\n");                                                                                             \
        }                                                                                                             \
    } while (0)

// ---- the platform: one thread, and a clock this file moves
static uint64_t clock_ms = 1000;
uint64_t plat_now_ns(void) { return clock_ms * 1000000u; }
static uint32_t thread_id = 7;
uint32_t plat_thread_id(void) { return thread_id; }
static int locked;
void plat_mutex_lock(PlatMutex *m) {
    (void)m;
    CHECK(!locked, "the adapter's lock was taken twice");
    locked = 1;
}
void plat_mutex_unlock(PlatMutex *m) { (void)m, locked = 0; }

static char logged[65536];
void rt_log(const char *fmt, ...) {
    size_t n = strlen(logged);
    if (n > sizeof logged - 600) n = 0;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(logged + n, 500, fmt, ap);
    va_end(ap);
    strcat(logged, "\n");
}
static int log_has(const char *text) { return strstr(logged, text) != NULL; }

// ---- guest memory: a block where the game's modules are, with room behind for what is allocated
enum { GUEST_BYTES = 0x7000000, ARENA = 0x6000000 };
static size_t arena_at = ARENA;
static int blocks;      // allocated and not freed
static int in_guest(uint64_t a, size_t n) {
    return a >= MOD_MAIN_BASE && a - MOD_MAIN_BASE <= GUEST_BYTES && n <= GUEST_BYTES - (a - MOD_MAIN_BASE);
}
int plat_mem_read(uint64_t a, void *out, size_t n) {
    if (!in_guest(a, n)) return 0;
    memcpy(out, (void *)(uintptr_t)a, n);
    return 1;
}
void *mem_kernel_alloc(uint64_t size, uint64_t align) {
    (void)align;
    size_t at = arena_at;
    arena_at += (size + 63) & ~63ull;
    if (arena_at > GUEST_BYTES) abort();
    blocks++;
    return (void *)(uintptr_t)(MOD_MAIN_BASE + at);
}
void mem_kernel_free(void *p, uint64_t size) {
    memset(p, 0xdd, size);
    blocks--;
}
static void put64(uint64_t a, uint64_t v) { memcpy((void *)(uintptr_t)a, &v, sizeof v); }
static void put32(uint64_t a, uint32_t v) { memcpy((void *)(uintptr_t)a, &v, sizeof v); }
static void put8(uint64_t a, uint8_t v) { *(uint8_t *)(uintptr_t)a = v; }
static uint8_t get8(uint64_t a) { return *(uint8_t *)(uintptr_t)a; }
static uint32_t get32(uint64_t a) {
    uint32_t v;
    memcpy(&v, (void *)(uintptr_t)a, sizeof v);
    return v;
}
static uint64_t get64(uint64_t a) {
    uint64_t v;
    memcpy(&v, (void *)(uintptr_t)a, sizeof v);
    return v;
}

// ---- host functions: called by the address they were registered at
static GuestFn fns[64];
static unsigned fn_count;
#define FN_BASE 0x70200000000ull
uint64_t hostfn_register(const char *name, GuestFn fn) {
    (void)name;
    fns[fn_count] = fn;
    return FN_BASE + 16 * fn_count++;
}

// ---- the loader: the modules are main, subsdk0 and sdk
static const RtLoaded sdk = {.name = "sdk", .base = 0x7005000000ull};
const RtLoaded *ldr_module(int i) { return i == 2 ? &sdk : NULL; }

// ---- the answer table: the rows are asked by hand
static int answer_rows;
static int (*story_member)(Cpu *c, uint32_t site), (*travel)(Cpu *c, uint32_t site);
int session_answer_owner(const char *name) { return !strcmp(name, "test") ? 3 : -1; }
static int answers_held;
void session_answers_hold(int on) { answers_held = on; }
int session_answer_row(int owner, uint32_t check, uint32_t site, int answer, int (*when)(Cpu *c, uint32_t site),
                       unsigned flags, const char *why) {
    CHECK(owner == 3 && check == SESSION_TEST_CHECK && answer == SESSION_DOWN && !flags && why, "row %#x", site);
    answer_rows++;
    if (when) *(site == 0xf0c14 ? &travel : &story_member) = when;
    return 1;
}

// ---- the add-on: what left for which station
enum { SENT_MAX = 4096 };
static struct {
    unsigned station, kind;
    size_t size;
    uint8_t bytes[64];
} sent[SENT_MAX];
static unsigned sent_count;
static const char *gave_up;
int coop_addon_send(unsigned station, unsigned kind, const void *bytes, size_t size) {
    CHECK(!locked, "a send with the adapter's lock held");
    if (sent_count == SENT_MAX) sent_count = 0;
    sent[sent_count].station = station;
    sent[sent_count].kind = kind;
    sent[sent_count].size = size;
    memcpy(sent[sent_count].bytes, bytes, size < 64 ? size : 64);
    sent_count++;
    return 1;
}
unsigned coop_addon_budget(unsigned station) { return 100 + station; }
void coop_addon_give_up(const char *why) {
    gave_up = why;
    coop_game_room(0, 0);
}
static int sent_state(unsigned station, unsigned type) {    // the index of the last one and 1; 0: none
    for (unsigned i = sent_count; i-- > 0;)
        if (sent[i].station == station && sent[i].kind == COOP_WIRE_STATE && sent[i].bytes[0] == DOMAIN_SESSION &&
            sent[i].bytes[1] == type)
            return (int)i + 1;
    return 0;
}
static int sent_world_type(unsigned station, unsigned type) {   // the index of the last one and 1; 0: none
    for (unsigned i = sent_count; i-- > 0;)
        if (sent[i].station == station && sent[i].kind == COOP_WIRE_STATE && sent[i].bytes[0] == DOMAIN_WORLD &&
            sent[i].bytes[1] == type)
            return (int)i + 1;
    return 0;
}
static unsigned sent_count_of(unsigned station, unsigned type) {
    unsigned n = 0;
    for (unsigned i = 0; i < sent_count; i++)
        n += sent[i].station == station && sent[i].kind == COOP_WIRE_STATE && sent[i].bytes[0] == DOMAIN_WORLD &&
             sent[i].bytes[1] == type;
    return n;
}
static uint32_t sent_sequence(int at) {
    uint32_t q;
    memcpy(&q, sent[at - 1].bytes + 4, 4);
    return q;
}
static unsigned sent_world(unsigned station) {    // how many of the owner's clock and weather left for that station
    unsigned n = 0;
    for (unsigned i = 0; i < sent_count; i++)
        n += sent[i].station == station && sent[i].kind == COOP_WIRE_STATE && sent[i].bytes[0] == DOMAIN_WORLD &&
             sent[i].bytes[1] == TYPE_WORLD && sent[i].size == HEADER + 4;
    return n;
}

// ---- the held party entries
static unsigned held;
int party_slot_hold(unsigned mask) {
    held = mask;
    return 1;
}
unsigned party_slots_reserved(void) { return held; }

// ---- the game
#define GAME(offset) (MOD_MAIN_BASE + (offset))
enum {
    CTRL = 0x5800000, ROOT = 0x5810000, SCENE = 0x5811000, ENV = 0x5812000, APP = 0x5813000, TASKS = 0x5814000,
    SESSION = 0x5820000, MANAGER = 0x5821000, SUBSCRIBER = 0x5822000, ACTOR = 0x5824000, CHANGE = 0x5825000,
    NOTES = 0x5826000,
};
static struct {
    uint64_t listener;
    char told[4096];            // what the listener heard, one word each
    int starts, refuse, never_ready, hold_session;
    int values;                 // session values delivered, and the last one
    uint8_t value[3];
    CoopPair operation;         // the reference the session's task holds
    uint64_t backend;           // the control block of the one the session's adapter owns
} game;

static void tell(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    size_t n = strlen(game.told);
    vsnprintf(game.told + n, sizeof game.told - n, fmt, ap);
    va_end(ap);
}

// libc++'s two releases on a control block: ours has host functions in its table, the game's own has none here.
static void control_release(Cpu *c, uint64_t control, int weak) {
    int64_t n = (int64_t)get64(control + 8 + 8 * (unsigned)weak);
    CHECK(n >= 0, "a reference too many was released");
    put64(control + 8 + 8 * (unsigned)weak, (uint64_t)(n - 1));
    if (n) return;
    uint64_t table = get64(control), fn = table ? get64(table + (weak ? 0x20 : 0x10)) : 0;
    if (fn >= FN_BASE) {
        c->x[0] = control;
        fns[(fn - FN_BASE) / 16](c);
    }
    if (!weak) control_release(c, control, 1);
}

// The game's start, as far as the hooks see it.
static void session_open(Cpu *c, uint64_t controller, uint64_t out, int host) {
    game.starts++;
    memset((void *)(uintptr_t)GAME(SESSION - 0x20), 0, 0x220);      // its control block is in front of it
    uint64_t task = GAME(TASKS + 0x400);
    memset((void *)(uintptr_t)task, 0, 0x200);
    put64(task, GAME(0x1ca14d8));
    put64(GAME(SESSION + 0x38), GAME(MANAGER));
    put64(GAME(MANAGER + 0x18), GAME(MANAGER + 0x100));
    put64(GAME(SESSION + 0x48), task);
    put64(controller + 0x18, GAME(SESSION));
    put64(controller + 0x20, GAME(SESSION - 0x20));
    if (host) {
        c->x[0] = controller + 8, c->x[30] = GAME(0x45cbbc);
        CHECK(rt_coop_start_config(c), "the service's configuration was not answered");
        c->x[30] = GAME(0x45cbc0);
        CHECK(!rt_coop_start_config(c), "another caller's configuration was answered");
    }
    if (!game.refuse) {
        c->x[0] = GAME(SESSION), c->x[8] = out;
        CHECK(!(host ? rt_coop_start_join(c) : rt_coop_start_host(c)), "the other start function was answered");
        CHECK(host ? rt_coop_start_host(c) : rt_coop_start_join(c), "the start was not answered");
        // the subscriber of the session's messages, and its subscription
        memset((void *)(uintptr_t)GAME(SUBSCRIBER - 0x20), 0, 0x1100);
        uint64_t context = get64(get64(GAME(SESSION + 0x108)) + 0x278);
        put64(GAME(SUBSCRIBER + 0xd0), get64(get64(context + 0x1f8) + 0x10));
        put32(GAME(SUBSCRIBER + 0x140), 1);
        put64(controller + 0x28, GAME(SUBSCRIBER));
        put64(controller + 0x30, GAME(SUBSCRIBER - 0x20));
        uint64_t given = GAME(SUBSCRIBER + 0x800);
        put64(given, GAME(0x1c5b418));
        put64(given + 0x40, GAME(0x1c5b6e8));
        c->x[0] = GAME(SUBSCRIBER + 0xd0), c->x[1] = given, c->x[2] = given + 0x40, c->x[8] = GAME(SUBSCRIBER + 0x148);
        CHECK(rt_coop_topic_subscribe(c), "the subscription was not answered");
        c->x[0] = GAME(SUBSCRIBER + 0xd0);
        CHECK(rt_coop_topic_allocator(c) && c->x[0] == GAME(0x1d81d78), "the topic's allocator");
        c->x[0] = GAME(SUBSCRIBER + 0x108);
        CHECK(!rt_coop_topic_allocator(c), "another topic was answered");
    }
    put64(controller + 0x92b0, (uint64_t)host);     // the host is in its own list
    put64(controller + 0x880, (uint64_t)host), put64(controller + 0x690, GAME(0x1c57308));
    put64(controller + 0x698, controller);
    put64(controller + 0xa90, (uint64_t)host), put64(controller + 0x8a0, GAME(0x1c57350));
    put64(controller + 0x8a8, controller);
}

// The controller lets go of the session, whose parts let go of ours.
static void session_close(Cpu *c, uint64_t controller) {
    if (!get64(controller + 0x18)) return;
    CHECK(answers_held, "the answers stopped before the game's session did");
    uint64_t x0 = c->x[0];      // the game's handler for the end: with the world there, and after a return to the title
    c->x[0] = GAME(SCENE);
    CHECK(!rt_coop_start_over(c), "the world was not told that the session is over");
    c->x[0] = 0;
    CHECK(rt_coop_start_over(c), "a world that is gone was told that the session is over");
    c->x[0] = x0;
    tell("close ");
    put64(controller + 0x18, 0), put64(controller + 0x20, 0);
    put8(GAME(TASKS + 0x409), 1);
    if (game.hold_session || !game.operation.control) return;
    control_release(c, game.operation.control, 0);
    game.operation.control = 0;
    control_release(c, get64(GAME(SESSION + 0x110)), 1);    // a weak reference; the adapter's is an owner's
    control_release(c, game.backend, 0);
    put64(GAME(SESSION - 0x18), get64(GAME(SESSION - 0x18)) - 1);
}

static unsigned station_in(uint64_t pair, uint8_t state) {
    uint64_t record = get64(pair);
    CHECK(get8(record + 8) == state, "a station's record has state %u", get8(record + 8));
    return (unsigned)get64(record);
}

// The party: four entries whose characters come and go some updates after they were asked for. A character is an actor
// with a row of its own in the game's table, and has two weapons, which go one update after it.
enum {
    PARTY_AT = 0x1df58d0, RECORDS_AT = 0x5830000, SAVE_AT = 0x5840000, ACTORS_AT = 0x5860000, ACTOR_BYTES = 0x400,
    OBJECTS_AT = 0x5900000, OBJECT_BYTES = 0x2000, INTERFACE_AT = 0x5858000, QUEUE_AT = 0x5859000, OWN_OBJECT = 0,
    COMPANION_OBJECT = 40,
};
static struct {
    unsigned rows;                  // of actors so far; 16 is the first
    struct { uint32_t handle, weapon[2]; int in; } going[16];
    struct { unsigned entry; uint64_t object; int in; } coming[16];
    int built, returned, updates, unregistered, parts, own_made, told_looks, companions_made, told_companion;
    float yaw;
    uint32_t none;                  // a build was asked for with no place for it
} party;

static uint32_t actor_new(uint64_t *actor) {
    unsigned row = 16 + party.rows++;
    uint32_t handle = row << 19 | (row + 100);
    uint64_t at = GAME(0x1dc1868) + row * 0x18ull, a = GAME(ACTORS_AT) + (row - 16) * (uint64_t)ACTOR_BYTES;
    CHECK(row < 16 + 0xa0000 / ACTOR_BYTES, "too many actors");
    memset((void *)(uintptr_t)a, 0, ACTOR_BYTES);
    put64(at + 0x10, a), put32(at + 0x20, handle & 0x7ffff), put32(a + 0x130, handle);
    if (actor) *actor = a;
    return handle;
}
static void actor_gone(uint32_t handle) {
    if (handle) put32(GAME(0x1dc1868) + (uint64_t)(handle >> 19) * 0x18 + 0x20, 0);
}
static uint64_t entry_at(unsigned e) { return GAME(PARTY_AT) + 0x14ull * e; }
static uint32_t in_entry(unsigned e) {
    uint32_t handle;
    memcpy(&handle, (void *)(uintptr_t)(entry_at(e) + 0xc), 4);
    return handle;
}
static uint64_t record_at(unsigned e) { return GAME(RECORDS_AT) + 0x28 + 0xb0ull * e; }
static uint64_t data_at(unsigned e) { return GAME(RECORDS_AT) + 0x510 + 0x748ull * e; }
static uint64_t list_at(unsigned e) { return GAME(SAVE_AT) + 0x1b5dc + 8ull * e; }
static uint64_t place(unsigned e, uint64_t object) {    // a character stands in the entry
    uint64_t a;
    uint32_t handle = actor_new(&a);
    put64(a, GAME(0x1c33200)), put8(a + 0xb4, 2), put8(a + 0x28e, (uint8_t)e), put32(a + 0xd0, 1u << 5);
    put64(a + 0x1f0, a + 0x300);
    put32(a + 0x180, actor_new(NULL)), put32(a + 0x184, actor_new(NULL));
    if (object) put64(a + 0x1c8, object), put64(a + 0x1d0, object - 0x20), put32(a + 0xd0, 1u << 6);
    put32(entry_at(e) + 0xc, handle), put8(entry_at(e) + 0x15, 1), put8(entry_at(e) + 0x16, 1);
    return a;
}
static void member_in(unsigned e) {                     // a story member stands in it, with its record and list entry
    place(e, 0);
    put8(record_at(e) + 0x12, 2), put8(data_at(e) + 0x78, 1), put8(data_at(e) + 0x100, (uint8_t)(40 + e));
    put64(list_at(e), 0x1000 + e);
}
static void go(uint32_t handle) {
    for (unsigned i = 0; i < 16; i++)
        if (!party.going[i].in) {
            uint64_t a = coop_actor(handle);
            party.going[i].handle = handle, party.going[i].in = 2;
            for (unsigned w = 0; w < 2; w++) party.going[i].weapon[w] = (uint32_t)get64(a + 0x180 + 4 * w);
            put32(a + 0xd0, (uint32_t)get64(a + 0xd0) | 1u << 16);
            return;
        }
}
static void come(unsigned e, uint64_t object) {
    for (unsigned i = 0; i < 16; i++)
        if (!party.coming[i].in) {
            party.coming[i].entry = e, party.coming[i].object = object, party.coming[i].in = 3;
            return;
        }
}
static void party_tick(void) {
    for (unsigned i = 0; i < 16; i++) {
        if (party.going[i].in && !--party.going[i].in)
            for (unsigned w = 0; w < 2; w++) actor_gone(party.going[i].weapon[w]);
        else if (party.going[i].in == 1) {
            for (unsigned e = 0; e < 4; e++)
                if (in_entry(e) == party.going[i].handle) put32(entry_at(e) + 0xc, 0);
            actor_gone(party.going[i].handle);
        }
        if (party.coming[i].in && !--party.coming[i].in) {
            unsigned e = party.coming[i].entry;
            CHECK(e >= 1 && e <= 3 && !in_entry(e), "a character was built into entry %u, where somebody stands", e);
            place(e, party.coming[i].object);
            if (party.coming[i].object) put8(record_at(e) + 0x12, 0x20), put8(data_at(e) + 0x78, 1);
        }
    }
}
// The game's own step for a station that left (main+0x44661c), with the generated call that looks the character up.
static void station_left(Cpu *c, unsigned station) {
    c->x[0] = station - 1;
    rt_coop_start_left(c);
    if (c->x[0] <= 3 && in_entry((unsigned)c->x[0])) go(in_entry((unsigned)c->x[0]));
}
static uint64_t object_at(unsigned station) { return GAME(OBJECTS_AT) + OBJECT_BYTES * (uint64_t)station + 0x20; }
static uint64_t object_new(unsigned station, int mine) {
    uint64_t o = object_at(station);
    memset((void *)(uintptr_t)(o - 0x20), 0, OBJECT_BYTES);
    put64(o, GAME(0x1c55b88)), put64(o + 8, o), put64(o + 0x10, o - 0x20), put64(o + 0x28, station);
    put8(o + 0x30, (uint8_t)mine);
    return o;
}
static int64_t owners(uint64_t object) { return (int64_t)get64(object - 0x18) + 1; }

// The game's calls about the party and the players' objects. 0: not one of them.
static int party_call(Cpu *c, uint64_t fn, const uint64_t *a, uint64_t x8, uint64_t *result) {
    *result = 0;
    switch (fn) {
    case 0x446720: {
        unsigned entry = (unsigned)get64(a[1] + 8) & 0xffffffffu;
        CHECK(entry < 4, "an object for party entry %u", entry);
        uint64_t o = object_new(entry ? COMPANION_OBJECT + entry : OWN_OBJECT, 1);
        put8(o + 0x1d8, (uint8_t)entry);
        if (entry) party.companions_made++;
        else party.own_made++;
        CHECK(a[0] == GAME(INTERFACE_AT) && get8(a[1] + 0x34) == 1, "the own player's description");
        CHECK(in_guest(x8, 16), "no place for the own player's object in x8");
        if (!in_guest(x8, 16)) return 1;
        put64(o - 0x10, 1);         // the weak reference that is given
        put64(x8, o), put64(x8 + 8, o - 0x20);
        return 1;
    }
    case 0x352374: put64(x8, 77); return 1;
    case 0x13e17f0:
        CHECK(a[0] == 0x70 && get64(a[1]) == 77, "the network part's memory");
        *result = GAME(NOTES + 0x600);
        return 1;
    case 0x1fe93c: put32(a[0] + 8, (uint32_t)get64(a[1])); return 1;
    case 0x1ed56c: put64(a[0] + 0x1d8, a[2]), party.parts++; return 1;
    case 0x1feadc: return 1;
    case 0x1ed5c4: {                // the part goes, and with it the character's reference to the object
        uint64_t control = get64(a[0] + 0x1d0);
        put64(a[0] + 0x1d8, 0), put64(a[0] + 0x1c8, 0), put64(a[0] + 0x1d0, 0), party.parts--;
        if (control) control_release(c, control, 1);
        return 1;
    }
    case 0xd5dc: memset((void *)(uintptr_t)a[0], 0, 0x348); return 1;
    case 0x34a700: memcpy((void *)(uintptr_t)a[0], (void *)(uintptr_t)GAME(SAVE_AT + 0xf8), 0x348); return 1;
    case 0x449710: {
        uint64_t o = get64(a[2]);
        CHECK(a[0] == GAME(INTERFACE_AT) && a[1] == 3 && get64(a[2] + 8) == o - 0x20, "looks for no object");
        if (get8(o + 0x56a)) put8(o + 0x56a, 0);        // the first data: no new version
        else put8(o + 0x560, (uint8_t)(get8(o + 0x560) + 1));
        if (o != object_at(OWN_OBJECT)) {
            unsigned entry = (unsigned)((o - object_at(COMPANION_OBJECT)) / OBJECT_BYTES);
            CHECK(entry >= 1 && entry <= 3 && a[3] == data_at(entry), "a companion's object was given other data");
            party.told_companion++;
            return 1;
        }
        CHECK(!memcmp((void *)(uintptr_t)a[3], (void *)(uintptr_t)GAME(SAVE_AT + 0xf8), 0x348), "other looks");
        party.told_looks++;
        return 1;
    }
    case 0x43e140: party.updates++; return 1;
    case 0x43e4c0: put8(a[0] + 0x1d8, (uint8_t)a[1]); return 1;
    case 0x43e380: party.unregistered++; return 1;
    case 0xbae8b0: control_release(c, a[0] - 0x20, 0); return 1;     // the session lets go of it
    case 0x1ef7e0: go((uint32_t)get64(a[0] + 0x130)); return 1;
    case 0x34c4f0:
        CHECK(!in_entry((unsigned)a[0]), "entry %u was cleared under its character", (unsigned)a[0]);
        put8(record_at((unsigned)a[0]) + 0x12, 0);
        memset((void *)(uintptr_t)data_at((unsigned)a[0]), 0, 0x748);
        return 1;
    case 0x34c380:
        put8(record_at((unsigned)a[0]) + 0x12, (uint8_t)a[1]);
        memcpy((void *)(uintptr_t)data_at((unsigned)a[0]), (void *)(uintptr_t)a[2], 0x348);
        return 1;
    case 0x34c4c0:
        memcpy((void *)(uintptr_t)(data_at((unsigned)a[0]) + 0x348), (void *)(uintptr_t)a[1], 0x400);
        return 1;
    case 0x346d84: put8(a[0] + 0x12, (uint8_t)a[1]); return 1;
    case 0x346dc0: put8(a[0] + 0x13, (uint8_t)a[1]); return 1;
    case 0x12be18: {
        uint32_t bits = (uint32_t)c->v[0];
        memcpy(&party.yaw, &bits, 4);
        party.returned++;
        come((unsigned)a[0], 0);
        return 1;
    }
    case 0x445f80:
        CHECK(a[0] == GAME(INTERFACE_AT) && a[1] == 0x4a && a[2] == 3 && a[3] == 1, "the command that builds a player");
        party.built++;
        come(get8(c->x[4] + 0x1d8), c->x[4]);
        return 1;
    default: return 0;
    }
}

static int world_call(Cpu *c, uint64_t fn, const uint64_t *a, uint64_t *result);
static int lift_call(uint64_t fn, const uint64_t *a, uint64_t *result);
static int foe_call(Cpu *c, uint64_t fn, const uint64_t *a, uint64_t x8, uint64_t *result);
uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    uint64_t a[8] = {0}, x8 = c->x[8], controller = GAME(CTRL);
    va_list ap;
    va_start(ap, n);
    for (int i = 0; i < n && i < 8; i++) a[i] = va_arg(ap, uint64_t);
    va_end(ap);
    CHECK(!locked, "a call into the game with the adapter's lock held");
    if (fn >= FN_BASE) {
        memcpy(c->x, a, sizeof a);
        fns[(fn - FN_BASE) / 16](c);
        return c->x[0];
    }
    if (fn == sdk.base + 0x5b7970) {
        control_release(c, a[0], 0);
        return 0;
    }
    uint64_t result;
    if (foe_call(c, fn - MOD_MAIN_BASE, a, x8, &result)) return result;
    if (party_call(c, fn - MOD_MAIN_BASE, a, x8, &result)) return result;
    if (world_call(c, fn - MOD_MAIN_BASE, a, &result)) return result;
    if (lift_call(fn - MOD_MAIN_BASE, a, &result)) return result;
    switch (fn - MOD_MAIN_BASE) {
    case 0x17329c0: control_release(c, a[0], 1); return 0;
    case 0x1732d30:
        if ((int64_t)get64(a[0] + 8) < 0) return 0;
        put64(a[0] + 8, get64(a[0] + 8) + 1);
        return a[0];
    case 0x45cab0:
        CHECK(a[1] == 4, "%u players asked for", (unsigned)a[1]);
        session_open(c, a[0], x8, 1);
        return 0;
    case 0x45d180: session_open(c, a[0], x8, 0); return 0;
    case 0x4dd2ec: session_close(c, a[0]); return 0;
    case 0x3bcd08: return !game.never_ready;
    case 0x111000: {        // the game's allocator; what it gives is not ours to free
        uint64_t p = coop_address(mem_kernel_alloc(a[1], a[2]));
        blocks--;
        return p;
    }
    case 0xc072f0:          // the session's adapter listens to the backend, and owns it
        game.listener = a[0];
        game.backend = get64(a[2] + 8);
        put64(game.backend + 8, get64(game.backend + 8) + 1);
        c->x[0] = get64(a[2]), c->x[1] = a[0];
        fns[(get64(get64(c->x[0]) + 8 * 6) - FN_BASE) / 16](c);
        return 0;
    case 0x160900:          // the task takes the function object's reference over and leaves an empty one
        game.operation = (CoopPair){get64(a[1] + 8), get64(a[1] + 16)};
        put64(GAME(0x111100), GAME(0x111104));
        put64(a[1], GAME(0x111100));
        return 0;
    case 0xbf7a48: return (uint32_t)get64(a[0] + 0x210);
    case 0xc07b80:
        tell("ready ");
        put64(GAME(SESSION + 0x88), GAME(MANAGER + 0x200));
        put8(GAME(MANAGER + 0x231), 1);
        put64(GAME(SESSION + 0xa8), controller + 0x10d8);
        return 0;
    case 0xc07ac0:
        CHECK(a[0] == game.listener, "another listener");
        tell("+%u ", station_in(a[1], 2));
        put64(controller + 0x92b0, get64(controller + 0x92b0) + 1);
        return 0;
    case 0xc07b20:
        tell("-%u ", station_in(a[1], 3));
        put64(controller + 0x92b0, get64(controller + 0x92b0) - 1);
        station_left(c, station_in(a[1], 3));
        return 0;
    case 0xc078f0: tell("%u:%u ", station_in(a[1], 2), get8(a[2])); return a[3] - a[2];
    case 0xc07bd0: tell("closed "); return 0;
    // the session's messages
    case 0x4da1d0: put64(a[1], GAME(0x1c5b470)); return 0;
    case 0x4dc42c: put64(a[1], GAME(0x1c5b740)); return 0;
    case 0x1046a40: put64(a[0], get64(a[1])); return 0;
    case 0x1046bc0: put64(a[0], 0); return 0;
    case 0x101dd54: put64(a[0], a[1]), put64(a[0] + 8, 0); return 0;
    case 0x101ddc4: return 1;
    case 0x101ed18: put64(x8, a[0]); return 0;
    case 0x4da318: {
        uint64_t state = get64(get64(a[1] + 0x50) + 0x18);
        game.values++;
        game.value[0] = get8(state + 1), game.value[1] = get8(state + 2), game.value[2] = get8(state + 0x28);
        return 0;
    }
    case 0x4dc5d8: put32(GAME(SUBSCRIBER + 0x140), 2); return 0;
    case 0xca4f14: return get8(a[0] + (a[1] == GAME(0x17cfc8a) ? 0 : a[1] == GAME(0x1781948) ? 1 : 2));
    default: return 0;
    }
}

// ---- the clock and the weather (coop_world.c): the clock's guard and object, the weather manager and its state
enum { WORLD_AT = 0x5f00000 };
static struct {
    int clock_sets, weather_sets, refuse;
} sky;
static void sky_is(unsigned minute, unsigned type) {
    put64(GAME(0x1d56040), GAME(WORLD_AT)), put8(GAME(WORLD_AT), 1);
    put64(GAME(0x1d56048), GAME(WORLD_AT + 0x100));
    float clock = minute * 30.0f;
    memcpy((void *)(uintptr_t)GAME(WORLD_AT + 0x130), &clock, 4);
    put64(GAME(0x1df5970), GAME(WORLD_AT + 0x200)), put64(GAME(WORLD_AT + 0x218), GAME(WORLD_AT + 0x300));
    put32(GAME(WORLD_AT + 0x30c), type);
}
static unsigned sky_minute(void) {
    float clock;
    memcpy(&clock, (void *)(uintptr_t)GAME(WORLD_AT + 0x130), 4);
    return (unsigned)(clock / 30.0f);
}
static unsigned sky_weather(void) {
    uint32_t type;
    memcpy(&type, (void *)(uintptr_t)GAME(WORLD_AT + 0x30c), 4);
    return type;
}
static int world_call(Cpu *c, uint64_t fn, const uint64_t *a, uint64_t *result) {
    *result = 0;
    if (fn == 0xed8b0) {        // the set-time routine (hour, minute, send on)
        CHECK(a[0] < 24 && a[1] < 60 && !a[2], "set-time with %llu:%llu flag %llu", (unsigned long long)a[0],
              (unsigned long long)a[1], (unsigned long long)a[2]);
        sky.clock_sets++;
        if (!sky.refuse) {
            float clock = (a[0] * 60 + a[1]) * 30.0f;
            memcpy((void *)(uintptr_t)GAME(WORLD_AT + 0x130), &clock, 4);
        }
        return 1;
    }
    if (fn == 0xe4110) {        // the weather's own apply (manager, area, row, type, duration)
        CHECK(a[0] == GAME(WORLD_AT + 0x200) && !a[1] && !a[2] && !c->x[4], "the weather applied with %llx %llu %llu, "
              "duration %llu", (unsigned long long)a[0], (unsigned long long)a[1], (unsigned long long)a[2],
              (unsigned long long)c->x[4]);
        sky.weather_sets++;
        if (!sky.refuse) put32(GAME(WORLD_AT + 0x30c), (uint32_t)a[3]);
        return 1;
    }
    return 0;
}

// ---- enemies (coop_enemies.c): their bodies and battle blocks, their objects, the list of remote enemies
enum { FOES_AT = 0x5f10000, FOE_OBJECTS = 16, FOE_OBJECT_BYTES = 0x2000, FOE_BATTLE_BYTES = 0x4000, FOE_BATTLES = 8 };
static struct {
    int on;                         // the test's calls are answered here
    unsigned objects, battles, made, updates, built, retired, demoted, unregistered, parts_gone;
    uint64_t made_args[8], made_stack[2];
} foe;
static uint64_t foe_object_at(unsigned i) { return GAME(FOES_AT) + FOE_OBJECT_BYTES * (uint64_t)i + 0x20; }
static uint64_t foe_list(void) { return GAME(FOES_AT + 0x40000); }
static void foes_reset(void) {
    memset(&foe, 0, sizeof foe);
    foe.on = 1;
    memset((void *)(uintptr_t)GAME(FOES_AT), 0, 0x60000);
    put64(GAME(0x1dfc490), GAME(FOES_AT + 0x50000)), put64(GAME(FOES_AT + 0x50000 + 0x88), foe_list());
    put32(foe_list() + 0x108c, 64), put8(foe_list() + 0xe46, 0xff);
    put64(GAME(0x1d55f48), GAME(FOES_AT + 0x50100)), put64(GAME(FOES_AT + 0x50100), GAME(FOES_AT + 0x50200));
}
// A body of an enemy where x and z are, with its enemy, level and HP.
static uint64_t foe_body(uint16_t data, uint16_t level, int32_t hp, float x, float z) {
    uint64_t a, battle = GAME(FOES_AT + 0x20000) + FOE_BATTLE_BYTES * (uint64_t)(foe.battles++ % FOE_BATTLES);
    actor_new(&a);
    float at[3] = {x, 0, z}, cosine = 1;
    put8(a + 0xb4, 5), memcpy((void *)(uintptr_t)(a + 0x28c), &data, 2), memcpy((void *)(uintptr_t)(a + 0x50), at, 12);
    memcpy((void *)(uintptr_t)(a + 0x38), &cosine, 4);
    put64(a + 0x200, battle), put32(battle + 0x250, (uint32_t)hp);
    memcpy((void *)(uintptr_t)(battle + 0x3e3e), &level, 2);
    return a;
}
// A placement spawns that body here, as the game's local spawn does: the body factory, then the set-up.
static void foe_spawned(uint64_t actor, uint32_t bank, uint32_t ordinal, uint32_t scale) {
    uint16_t data;
    memcpy(&data, (void *)(uintptr_t)(actor + 0x28c), 2);
    Cpu at = {0};
    at.x[0] = data, at.x[1] = scale, at.x[30] = GAME(0x384ea8);
    rt_coop_enemy_body(&at);
    memset(&at, 0, sizeof at);
    at.x[0] = actor, at.x[1] = bank, at.x[2] = ordinal, at.x[3] = data, at.x[30] = GAME(0x384bcc);
    rt_coop_enemy_placed(&at);
}
// The spawn's entry with the network argument 0, from a placement: what the hook answers, and the argument after it.
static int foe_spawn(unsigned *network, uint64_t from) {
    Cpu at = {0};
    at.x[0] = 0x1234, at.x[6] = 0, at.x[30] = GAME(from);
    int answered = rt_coop_enemy_spawn(&at);
    *network = (unsigned)at.x[6];
    return answered ? (at.x[0] == 0 ? 1 : 2) : 0;
}
// A placement's spawning update from its caller (or another): 1 when the hook keeps it from running.
static int foe_placement(uint64_t from) {
    Cpu at = {0};
    at.x[0] = 0x1234, at.x[30] = GAME(from);
    return rt_coop_enemy_placement(&at);
}
// An object of the owner's enemy as the session made it on this game: id, station, state of its arrival.
static uint64_t foe_object(unsigned i, uint64_t id, unsigned station, int mine, uint16_t data, uint8_t level) {
    uint64_t o = foe_object_at(i);
    memset((void *)(uintptr_t)(o - 0x20), 0, FOE_OBJECT_BYTES);
    put64(o, GAME(0x1c557f8)), put64(o + 0x10, o - 0x20), put64(o + 0x20, id), put64(o + 0x28, station);
    put8(o + 0x30, (uint8_t)mine), put32(o + 0x180, 100);
    memcpy((void *)(uintptr_t)(o + 0x21a), &data, 2), put8(o + 0x21e, level);
    put64(o + 0x58, (uint64_t)-1);
    return o;
}
static void foe_arrived(uint64_t o) {           // its keys and HP have come, and its record
    put64(o + 0x58, 1), put8(o + 0x260, 1), put32(o + 0x264, 500), put64(o + 0x38, o + 0x1900);
}
static void foe_read(uint64_t o, uint64_t from) {
    Cpu at = {0};
    at.x[0] = o, at.x[30] = GAME(from);
    rt_coop_enemy_read(&at);
}
static int foe_call(Cpu *c, uint64_t fn, const uint64_t *a, uint64_t x8, uint64_t *result) {
    *result = 0;
    if (!foe.on) return 0;
    switch (fn) {
    case 0x443de8: {        // the interface makes the object of a body that stands: a weak reference in x8's pair
        memcpy(foe.made_args, a, sizeof foe.made_args);
        foe.made_stack[0] = get64(c->sp), foe.made_stack[1] = get64(c->sp + 8);
        CHECK(in_guest(x8, 16) && a[0] == GAME(INTERFACE_AT), "the object's call: x8 %llx", (unsigned long long)x8);
        uint64_t o = foe_object(foe.objects++, 0x1000000000000ull + foe.made, 1, 1, (uint16_t)a[4],
                                (uint8_t)foe.made_stack[0]);
        put32(o + 0x60, (uint32_t)foe.made_stack[1]);
        foe.made++;
        put64(x8, o), put64(x8 + 8, o - 0x20);
        return 1;
    }
    case 0x13e17f0: *result = GAME(FOES_AT + 0x58000) + 0x80 * (uint64_t)foe.made; return 1;   // a network part
    case 0x1ed56c: put64(a[0] + 0x1d8, a[2]); return 1;
    case 0x1ed5c4: put64(a[0] + 0x1d8, 0), foe.parts_gone++; return 1;
    case 0x43af2c:
        CHECK(get64(a[0] + 0x1788) == (get64(a[0] + 0x64) & 0xffff), "the object's state was not posted first");
        foe.updates++;
        return 1;
    case 0x43b0f0: foe.demoted++; return 1;
    case 0xbae8b0: foe.unregistered++; return 1;
    case 0x45a3e0:          // the typed lookup by id: the object with a weak reference, or nothing
        put64(x8, 0), put64(x8 + 8, 0);
        CHECK(a[0] == GAME(FOES_AT + 0x50200), "the lookup's table");
        for (unsigned i = 0; i < foe.objects + 8 && i < FOE_OBJECTS; i++) {
            uint64_t o = foe_object_at(i);
            if (get64(o) != GAME(0x1c557f8) || get64(o + 0x20) != a[1]) continue;
            put64(o - 0x10, get64(o - 0x10) + 1);
            put64(x8, o), put64(x8 + 8, o - 0x20);
            break;
        }
        return 1;
    case 0x124360: {        // the builder of a copy: a body tied to the object, the tail of the remote list
        uint64_t id = get64(a[0]), list = foe_list(), body = 0;
        for (unsigned i = 0; i < FOE_OBJECTS; i++)
            if (!body && get64(foe_object_at(i)) == GAME(0x1c557f8) && get64(foe_object_at(i) + 0x20) == id)
                body = foe_body((uint16_t)get32(a[0] + 0x1a), get8(a[0] + 0x22), 500, 0, 0),
                put64(body + 0x1c8, foe_object_at(i));
        if (!body) return *result = 3, 1;
        put32(list + 0x108c, get32(list + 0x108c) - 1);
        uint8_t tail = (uint8_t)(get8(list + 0xe46) + 1);
        put8(list + 0xe46, tail), put32(list + 0xe40 + 8ull * tail, get64(body + 0x130));
        CHECK(!get8(a[0] + 0x10) && !get8(a[0] + 0x11) && (get32(a[0] + 0x20) & 0xffff) == 100,
              "the copy's description");
        foe.built++;
        return 1;
    }
    case 0x1ef7e0: foe.retired++, actor_gone((uint32_t)get64(a[0] + 0x130)); return 1;
    default: return 0;
    }
}

// ---- a lift platform (coop_lift.c): the image's state addresses, the platform, its data and its model
enum { LIFT_AT = 0x5f02000 };
static struct {
    unsigned model;                 // where the model answers: COOP_LIFT_A (0xcf), COOP_LIFT_B (0xd0), else neither
    int flags, arrivals;
    uint64_t flag_index, flag_value, arrived;
} lift;
static uint64_t platform(void) { return GAME(LIFT_AT); }
static void lift_rests(unsigned place) {
    put64(platform() + 0x138, GAME(place == COOP_LIFT_A ? 0x38fecc : place == COOP_LIFT_B ? 0x38ff54 : 0x39081c));
    put64(platform() + 0x140, 0);
}
static void lift_is(uint16_t key, unsigned place) {
    memset(&lift, 0, sizeof lift);
    memset((void *)(uintptr_t)GAME(LIFT_AT), 0, 0x1000);
    put64(GAME(0x1d59cd8), GAME(0x38fecc)), put64(GAME(0x1d59ce0), GAME(0x38ff54));
    put64(GAME(0x1d59cc0), GAME(0x390664));
    put64(platform() + 0x70, GAME(LIFT_AT + 0x400)), put32(GAME(LIFT_AT + 0x400), key);
    put64(GAME(LIFT_AT + 0x800 + 0x20), 1);
    lift_rests(place);
    lift.model = place;
}
static void lift_update(void) {
    Cpu u = {0};
    u.x[0] = platform();
    rt_coop_lift(&u);
}
static int lift_call(uint64_t fn, const uint64_t *a, uint64_t *result) {
    *result = 0;
    switch (fn) {
    case 0x38b980: *result = GAME(LIFT_AT + 0x800); return 1;     // the platform's model
    case 0x1f81c8:
        CHECK(a[0] == GAME(LIFT_AT + 0x800), "a model question about %llx", (unsigned long long)a[0]);
        *result = (a[1] == 0xcf && lift.model == COOP_LIFT_A) || (a[1] == 0xd0 && lift.model == COOP_LIFT_B);
        return 1;
    case 0xc94a0:
        CHECK(a[0] == 1 && !a[3], "a flag set with type %llu, notify %llu", (unsigned long long)a[0],
              (unsigned long long)a[3]);
        lift.flags++, lift.flag_index = a[1], lift.flag_value = a[2];
        return 1;
    case 0x18cb94:
        CHECK(a[0] == GAME(LIFT_AT + 0x800) && a[1] == 0x1ca, "the arrival's animation");
        lift.arrivals++, lift.arrived = a[2];
        return 1;
    case 0x18cb88: return 1;
    default: return 0;
    }
}
static void world_message(unsigned station, unsigned type, uint32_t sequence, const void *fields, size_t size);
static void lifts_say(unsigned station, uint32_t sequence, uint16_t key, unsigned place, unsigned starts,
                      unsigned rides) {
    uint8_t r[4];
    coop_lift_encode(&(CoopLift){key, (uint8_t)place, (uint8_t)starts, (uint8_t)rides}, r);
    world_message(station, TYPE_LIFTS, sequence, r, 4);
}
static int lift_told(unsigned station, CoopLift *p) {       // what this game told that station last
    int at = sent_world_type(station, TYPE_LIFTS);
    return at && sent[at - 1].size == HEADER + 4 && coop_lift_decode(sent[at - 1].bytes + HEADER, p);
}

// ---- the dev warp's moves (dev_warp.c), which travelling with the owner asks for
static struct {
    uint32_t zone, skip;
    float p[3], facing, asked_p[3], asked_facing;
    int there, refuse, requests, skips;
    uint32_t asked_zone;
} warp;
uint32_t dev_warp_zone(void) { return warp.zone; }
int dev_warp_player_pos(float p[3]) {
    if (warp.there) memcpy(p, warp.p, sizeof warp.p);
    return warp.there;
}
int dev_warp_player_facing(float *deg) {
    *deg = warp.facing;
    return warp.there;
}
int dev_warp_request(uint32_t zone, const float p[3], float rot) {
    if (warp.refuse) return 0;
    warp.requests++, warp.asked_zone = zone, warp.asked_facing = rot;
    memcpy(warp.asked_p, p, sizeof warp.asked_p);
    return 1;
}
int dev_warp_request_skip(uint32_t id) {
    if (warp.refuse) return 0;
    warp.skips++, warp.skip = id;
    return 1;
}

static Cpu cpu;
static void step(unsigned ms) {
    clock_ms += ms;
    party_tick();
    Cpu before = cpu;
    rt_coop_controller_update(&cpu, GAME(CTRL));
    CHECK(!memcmp(&before, &cpu, offsetof(Cpu, fpcr)), "the update changed the game's registers");
    CHECK(answers_held == (g.state != NO_SESSION), "the answers last as long as the game's session");
}
static void steps(unsigned count) {
    while (count--) step(100);
}

static void world(int up) { put32(GAME(0x1f97dbc), up ? 0 : 1); }
static void game_reset(void) {
    memset(&game, 0, sizeof game);
    gave_up = NULL;
    logged[0] = 0;
    sent_count = 0;
    memset((void *)(uintptr_t)GAME(CTRL), 0, 0x10000);
    put64(GAME(CTRL + 8), GAME(ENV));
    world(1);
}
static void game_setup(void) {
    put64(GAME(0x1e0cc48), GAME(ROOT)), put64(GAME(ROOT + 0x78), GAME(SCENE));
    put64(GAME(SCENE + 0xcf0), GAME(CTRL)), put64(GAME(SCENE + 0xcf8), GAME(CTRL + 0xf000));
    put64(GAME(0x1ff39b8), GAME(APP)), put64(GAME(APP + 0x18), GAME(APP + 0x100));
    put64(GAME(ROOT + 0x30), GAME(TASKS)), put64(GAME(APP + 0x60), GAME(TASKS + 0x200));
    put64(GAME(TASKS), GAME(0x1ca14d8)), put64(GAME(TASKS + 0x200), GAME(0x1ca14d8));
    put64(GAME(0x1d81d78), GAME(0x112000)), put64(GAME(0x112010), GAME(0x111000));
    for (unsigned i = 0; i < 4; i++) put64(GAME(0x1d5a2b0 + 8 * i), GAME(0x113000));
    // the player: party entry 0 names row 3 of the actors, generation 5
    uint32_t handle = 3u << 19 | 5;
    put8(GAME(0x1df58d0 + 0x15), 1), put32(GAME(0x1df58d0 + 0xc), handle);
    put32(GAME(0x1dc1868 + 3 * 0x18 + 0x20), 5), put64(GAME(0x1dc1868 + 3 * 0x18 + 0x10), GAME(ACTOR));
    put8(GAME(ACTOR + 0xb4), 2), put32(GAME(ACTOR + 0x130), handle), put64(GAME(ACTOR + 0x1f0), GAME(ACTOR + 0x800));
    put64(GAME(0x26d7228), GAME(CHANGE));
    memcpy((void *)(uintptr_t)GAME(0x1f97ed8), "ma9990", 7);
}

// ---- the other members
static CoopPeer members[STATIONS + 1];
static uint32_t arrivals = 1;
static void member(unsigned station, int there) {
    if (there)
        members[station] = (CoopPeer){.id = (uint8_t)station, .station = (uint8_t)station, .arrival = ++arrivals};
    coop_game_member(&members[station], there);
}
static void says(unsigned station, unsigned type, uint32_t sequence, const void *fields, size_t size) {
    uint8_t m[16] = {0, (uint8_t)type};
    memcpy(m + 4, &sequence, 4);
    if (size) memcpy(m + HEADER, fields, size);
    coop_game_message(&members[station], COOP_WIRE_STATE, m, HEADER + size);
}
static void world_says(unsigned station, uint32_t sequence, unsigned minute, unsigned type) {
    uint8_t m[HEADER + 4] = {DOMAIN_WORLD, TYPE_WORLD, 0, 0, 0, 0, 0, 0, (uint8_t)minute, (uint8_t)(minute >> 8),
                             (uint8_t)type, (uint8_t)(type >> 8)};
    memcpy(m + 4, &sequence, 4);
    coop_game_message(&members[station], COOP_WIRE_STATE, m, sizeof m);
}
static void world_message(unsigned station, unsigned type, uint32_t sequence, const void *fields, size_t size) {
    uint8_t m[HEADER + 24] = {DOMAIN_WORLD, (uint8_t)type};
    memcpy(m + 4, &sequence, 4);
    if (size) memcpy(m + HEADER, fields, size);
    coop_game_message(&members[station], COOP_WIRE_STATE, m, HEADER + size);
}
static void status(unsigned station, uint8_t flags) { says(station, TYPE_STATUS, 1, &flags, 1); }
static void packet(unsigned station, uint8_t first, size_t size) {
    uint8_t p[COOP_TP_PACKET] = {first};
    coop_game_message(&members[station], COOP_WIRE_CARRIER, p, size);
}
static int told_is(const char *text) { return !strcmp(game.told, text); }
enum { BOTH = STATUS_WORLD | STATUS_SESSION };

// ---- the cases
static void no_room(void) {
    game_reset();
    steps(50);
    CHECK(!sent_count && !game.starts && !logged[0], "without a room the update did something");
    cpu.x[0] = GAME(SESSION), cpu.x[30] = GAME(0x45cbbc);
    cpu.x[0] = 2;
    rt_coop_start_left(&cpu);
    CHECK(cpu.x[0] == 2, "a party entry of the game's own online session was replaced");
    cpu.x[0] = 0;
    CHECK(!rt_coop_start_over(&cpu), "the end of the game's own online session was changed");
    CHECK(!rt_coop_start_host(&cpu) && !rt_coop_start_join(&cpu) && !rt_coop_start_config(&cpu) &&
          !rt_coop_start_connection(&cpu) && !rt_coop_topic_allocator(&cpu) && !rt_coop_topic_subscribe(&cpu) &&
          !rt_coop_topic_publish(&cpu), "a hook answered without a session");
    memset(&cpu, 0, sizeof cpu);
}

static void story_members(void) {
    uint64_t records = GAME(NOTES + 0x400);
    put64(GAME(0x1f90530), records);
    static const uint8_t mode[4] = {1, 2, 0x20, 0x0a};      // this player, a story member, another game's player, a hire
    for (unsigned i = 0; i < 4; i++) put8(records + 0x28 + 0xb0 * i + 0x12, mode[i]);
    static const int yes[6] = {0, 1, 0, 1, 0, 0};
    for (unsigned i = 0; i < 6; i++) {
        cpu.x[19] = i, cpu.x[21] = 99;
        CHECK(story_member(&cpu, 0xc3b70) == yes[i], "party entry %u", i);
        cpu.x[19] = 99, cpu.x[21] = i;
        CHECK(story_member(&cpu, 0xc5b20) == yes[i], "party entry %u, the stand-in", i);
    }
    memset(&cpu, 0, sizeof cpu);
}

// The "not now" conditions of a fast travel ask for the map and for the map's state, and for others too.
static void travel_answers(void) {
    static const struct { uint32_t caller; int yes; } asks[] = {{0x562cb8, 1}, {0x4162dc, 1}, {0x4162f0, 0}, {0, 0}};
    uint64_t frame = GAME(NOTES + 0x400);
    for (unsigned i = 0; i < sizeof asks / sizeof *asks; i++) {
        put64(frame + 0x18, GAME(asks[i].caller));
        cpu.sp = frame;
        CHECK(travel(&cpu, 0xf0c14) == asks[i].yes, "a fast travel asked for by main+%#x", asks[i].caller);
    }
    memset(&cpu, 0, sizeof cpu);
}

static void host_of_three(void) {
    game_reset();
    int before = blocks;
    coop_game_room(1, 1);
    member(2, 1);
    status(2, 0);
    steps(40);
    CHECK(!game.starts, "the host started for a member whose world is not up");
    int s = sent_state(2, TYPE_STATUS);
    CHECK(s && sent[s - 1].bytes[HEADER] == STATUS_WORLD, "the host did not say that its world is up");
    unsigned count = sent_count;
    steps(12);
    CHECK(sent_count - count == 4, "%u statuses in 1.2 s of 100 ms updates", sent_count - count);
    status(2, STATUS_WORLD);
    steps(3);
    CHECK(game.starts == 1 && told_is("ready "), "one start: %d, '%s'", game.starts, game.told);
    s = sent_state(2, TYPE_STATUS);
    CHECK(s && sent[s - 1].bytes[HEADER] == BOTH, "the host did not say that its session is up");

    // packets before the member is shown are kept, in order
    packet(2, 11, 100), packet(2, 12, COOP_TP_PACKET);
    steps(3);
    CHECK(told_is("ready "), "a packet from a station the game does not know: '%s'", game.told);
    status(2, BOTH);
    packet(2, 13, 8);
    step(16);
    CHECK(told_is("ready +2 2:11 2:12 2:13 "), "the order of packets: '%s'", game.told);
    CHECK(log_has("up, 2 of 2 players"), "the session is up: %s", logged);

    // two more, and one of them is not ready at first
    member(3, 1), member(4, 1);
    status(3, BOTH), status(4, STATUS_WORLD);
    packet(3, 31, 8), packet(4, 41, 8);
    step(16);
    status(4, BOTH);
    step(16);
    CHECK(told_is("ready +2 2:11 2:12 2:13 +3 3:31 +4 4:41 "), "three members: '%s'", game.told);

    // what the game sends goes to the station it names
    uint64_t backend = get64(GAME(SESSION + 0x108)), table = get64(backend), pieces = GAME(NOTES + 0x100);
    uint64_t text = GAME(NOTES + 0x200), pair = GAME(NOTES);
    memcpy((void *)(uintptr_t)text, "abcdef", 6);
    put64(pieces, 2);
    put64(pieces + 8, text), put64(pieces + 16, text + 2);
    put64(pieces + 24, text + 2), put64(pieces + 32, text + 6);
    for (unsigned station = 2; station <= 4; station++) {
        put64(pair, g.provider->record[station].object);
        CHECK(rt_call(&cpu, get64(table + 8 * 9), 3, backend, pair, pieces) == 1, "a send to %u", station);
        CHECK(sent[sent_count - 1].station == station && sent[sent_count - 1].kind == COOP_WIRE_CARRIER &&
              sent[sent_count - 1].size == 6 && !memcmp(sent[sent_count - 1].bytes, "abcdef", 6),
              "what was sent to %u", station);
        CHECK(rt_call(&cpu, get64(table + 8 * 10), 2, backend, pair) == COOP_TP_PACKET, "the capacity");
        CHECK(rt_call(&cpu, get64(table + 8 * 11), 2, backend, pair) == 100 + station, "the budget of %u", station);
    }
    count = sent_count;
    put64(pieces + 32, text + 2000);
    CHECK(!rt_call(&cpu, get64(table + 8 * 9), 3, backend, pair, pieces), "a packet that is too long");
    put64(pieces + 32, text + 6);
    put64(pair, g.provider->host.object);
    CHECK(!rt_call(&cpu, get64(table + 8 * 9), 3, backend, pair, pieces) && sent_count == count, "a send to itself");
    CHECK(rt_call(&cpu, get64(table + 8 * 4), 1, backend) == STATE_OPEN, "the state");
    CHECK(!rt_call(&cpu, get64(table + 8 * 3), 1, backend), "done while it is open");
    cpu.x[30] = GAME(0x3bd080), cpu.x[19] = GAME(SESSION);
    CHECK(rt_coop_start_connection(&cpu) && cpu.x[0] == 1, "the network is there");
    memset(&cpu, 0, sizeof cpu);

    // one leaves; another leaves and is back before the next update
    game.told[0] = 0;
    member(3, 0);
    packet(4, 42, 8);
    packet(2, 98, 8);
    member(2, 0);
    member(2, 1);
    status(2, BOTH);
    packet(2, 21, 8);
    step(16);
    CHECK(told_is("-2 +2 -3 4:42 2:21 "), "leaving and coming back: '%s'", game.told);

    // the room ends
    game.told[0] = 0;
    coop_game_room(0, 0);
    steps(3);
    CHECK(told_is("close -2 -4 closed "), "the end: '%s'", game.told);
    CHECK(log_has("has ended after"), "the end was not finished: %s", logged);
    CHECK(!gave_up && blocks == before, "%d blocks left", blocks - before);
    count = sent_count;
    steps(20);
    CHECK(sent_count == count, "messages after the end");
}

static void joining(void) {
    game_reset();
    int before = blocks;
    coop_game_room(1, 3);
    member(1, 1), member(2, 1);
    status(1, STATUS_WORLD), status(2, BOTH);
    steps(40);
    CHECK(!game.starts, "joined before the host's session was there");
    world(0);
    step(16);
    status(1, BOTH);
    steps(30);
    CHECK(!game.starts, "joined outside the world");
    world(1);
    steps(15);
    CHECK(!game.starts, "joined before the player stood for two seconds");
    steps(10);
    CHECK(game.starts == 1 && told_is("ready +1 +2 "), "joined: '%s'", game.told);
    CHECK((uint32_t)get64(get64(GAME(SESSION + 0x108)) + 0x210) == 3, "this game's station");

    // the session's messages: the default first, then what the host published, taken once and answered each time
    CHECK(game.values == 1 && !game.value[0] && !game.value[1] && !game.value[2], "the first of %d", game.values);
    uint8_t value[3] = {1, 0, 1};
    for (int i = 0; i < 2; i++) {
        says(1, TYPE_TOPIC, 40, value, sizeof value);
        sent_count = 0;
        step(16);
        int s = sent_state(1, TYPE_TOPIC_HAVE);
        CHECK(s && sent[s - 1].bytes[4] == 40, "no answer to the host's value");
    }
    CHECK(game.values == 2 && game.value[0] == 1 && !game.value[1] && game.value[2] == 1, "the host's value");
    coop_game_room(0, 0);
    steps(3);
    CHECK(log_has("has ended after") && blocks == before, "%d blocks left", blocks - before);
}

static void publishing(void) {
    game_reset();
    coop_game_room(1, 1);
    member(2, 1), member(3, 1);
    status(2, BOTH), status(3, BOTH);
    steps(25);
    CHECK(told_is("ready +2 +3 "), "'%s'", game.told);
    uint64_t properties = GAME(NOTES), out = GAME(NOTES + 0x100);
    put8(properties, 1), put8(properties + 1, 1), put8(properties + 2, 0);
    cpu.x[0] = get64(get64(GAME(SESSION + 0x108)) + 0x278), cpu.x[2] = properties, cpu.x[8] = out;
    thread_id = 8;
    logged[0] = 0;
    CHECK(!rt_coop_topic_publish(&cpu), "a publication on another thread was answered");
    CHECK(strstr(logged, "on another thread"), "a publication on another thread was not logged: '%s'", logged);
    logged[0] = 0;
    CHECK(!rt_coop_topic_publish(&cpu) && !strstr(logged, "on another thread"), "the second one was logged again");
    thread_id = 7;
    CHECK(rt_coop_topic_publish(&cpu), "the publication was not answered");
    memset(&cpu, 0, sizeof cpu);
    uint64_t operation = get64(out), operation_status = get64(get64(operation) + 8 * 4);
    sent_count = 0;
    step(16);
    int two = sent_state(2, TYPE_TOPIC), three = sent_state(3, TYPE_TOPIC);
    CHECK(two && three && sent[two - 1].bytes[HEADER] == 1 && sent[two - 1].bytes[HEADER + 1] == 1 &&
          !sent[two - 1].bytes[HEADER + 2], "what was published");
    uint32_t sequence;
    memcpy(&sequence, sent[two ? two - 1 : 0].bytes + 4, 4);
    says(2, TYPE_TOPIC_HAVE, sequence, NULL, 0);
    step(16);
    Cpu other = {0};
    CHECK(rt_call(&other, operation_status, 1, operation) == COOP_OPERATION_PENDING, "done with one answer of two");
    sent_count = 0;
    step(260);
    CHECK(!sent_state(2, TYPE_TOPIC) && sent_state(3, TYPE_TOPIC), "repeated to the one that did not answer");
    says(3, TYPE_TOPIC_HAVE, sequence, NULL, 0);
    step(16);
    CHECK(rt_call(&other, operation_status, 1, operation) == COOP_OPERATION_DONE, "not done with both answers");
    control_release(&other, get64(out + 8), 0);
    // one that comes later gets the value as it is
    member(4, 1);
    status(4, BOTH);
    sent_count = 0;
    step(16);
    CHECK(sent_state(4, TYPE_TOPIC) && !sent_state(2, TYPE_TOPIC), "the value for a late member");
    coop_game_room(0, 0);
    steps(3);
    CHECK(log_has("has ended after"), "%s", logged);
}

static void room_with_two(void) {
    coop_game_room(1, 1);
    member(2, 1);
    status(2, BOTH);
}

static void failing(void) {
    // the game does not build the session
    game_reset();
    int before = blocks;
    game.refuse = 1;
    room_with_two();
    steps(30);
    CHECK(gave_up && log_has("has ended after") && blocks == before, "a start the game refused: %s", logged);

    // it is never up
    game_reset();
    game.never_ready = 1;
    room_with_two();
    steps(280);
    CHECK(!gave_up, "gave up early");
    steps(60);
    CHECK(gave_up && log_has("not up in time") && log_has("has ended after") && blocks == before, "never up: %s", logged);

    // the game closes it by itself
    game_reset();
    room_with_two();
    steps(25);
    Cpu other = {0};
    session_close(&other, GAME(CTRL));
    steps(5);
    CHECK(gave_up && log_has("the game closed it") && log_has("has ended after") && blocks == before,
          "closed by the game: %s", logged);

    // the game keeps something of it for longer than ten seconds: the hooks go on, and a new room waits for it
    game_reset();
    game.hold_session = 1;
    room_with_two();
    steps(25);
    coop_game_room(0, 0);
    steps(50);
    CHECK(!log_has("has ended after"), "ended while the game holds it");
    steps(60);
    CHECK(log_has("still holds the ended play session") && !log_has("has ended after") && !gave_up, "%s", logged);
    cpu.x[0] = 0;
    CHECK(rt_coop_start_over(&cpu), "a late end without a world was told to it");
    cpu.x[0] = 1;
    rt_coop_start_left(&cpu);
    CHECK(cpu.x[0] == 4, "a story member was found by a late end");
    cpu.x[0] = GAME(NOTES), cpu.x[8] = 0;
    uint64_t topic = get64(get64(get64(GAME(SESSION + 0x108)) + 0x278) + 0x1f8);
    put64(GAME(NOTES), get64(topic + 0x10));
    CHECK(rt_coop_topic_allocator(&cpu), "the topic went before the session");
    memset(&cpu, 0, sizeof cpu);
    room_with_two();
    steps(5);
    CHECK(game.starts == 1 && gave_up && strstr(gave_up, "the last play session"), "a room beside it: %s", logged);
    coop_game_room(0, 0);
    Cpu late = {0};
    control_release(&late, game.operation.control, 0);      // the game lets go after all
    control_release(&late, get64(GAME(SESSION + 0x110)), 1);
    control_release(&late, game.backend, 0);
    put64(GAME(SESSION - 0x18), get64(GAME(SESSION - 0x18)) - 1);
    steps(3);
    CHECK(log_has("has ended after") && blocks == before, "the late end: %s", logged);
    game_reset();
    room_with_two();
    steps(30);
    CHECK(game.starts == 1 && told_is("ready +2 "), "the next room: %d '%s'", game.starts, game.told);
    coop_game_room(0, 0);
    steps(3);
    CHECK(strstr(game.told, "closed") && blocks == before, "the next room's end: '%s'", game.told);
}

static void too_much(void) {
    game_reset();
    coop_game_room(1, 1);
    member(2, 1);
    member(3, 1);
    for (int i = 0; i < INBOX_MAX + 50; i++) packet(2, 1, 8);
    CHECK(waiting[2] == INBOX_MAX && dropped == 50, "%u waiting, %u dropped", waiting[2], dropped);
    uint8_t value[3] = {1, 0, 0};
    for (uint32_t i = 1; i <= 40; i++) value[1] = i == 40, says(3, TYPE_TOPIC, i, value, sizeof value);
    const Message *last = (const Message *)((char *)inbox_end - offsetof(Message, next));
    CHECK(waiting[3] == 1 && dropped == 50 && last->station == 3 && sequence_of(last) == 40,
          "the repeats of a value: %u waiting", waiting[3]);
    packet(3, 1, 8);
    CHECK(waiting[3] == 2 && dropped == 50, "another station has its own place");
    uint8_t bad[3] = {0, TYPE_STATUS, 0};
    coop_game_message(&members[2], COOP_WIRE_STATE, bad, sizeof bad);       // shorter than its header
    coop_game_message(&members[2], COOP_WIRE_LINK, bad, sizeof bad);
    coop_game_room(0, 0);
    CHECK(!waiting[2] && !waiting[3] && !inbox, "messages of a room that ended");
    step(16);
    CHECK(!atomic_load(&awake), "the update still has something to do");
}

// ---- the players in the world
static void own_player(void) {      // another character of this game's player, as after a change of scene
    uint64_t a = place(0, 0);
    float sine = 1, yaw = 0.5f;
    memcpy((void *)(uintptr_t)(a + 0x30), &sine, 4), memcpy((void *)(uintptr_t)(a + 0x64), &yaw, 4);
}
static void party_reset(unsigned members_mask) {
    game_reset();
    memset(&party, 0, sizeof party);
    held = 0;
    memset((void *)(uintptr_t)GAME(RECORDS_AT), 0, 0x8000), memset((void *)(uintptr_t)GAME(SAVE_AT), 0, 0x1c000);
    memset((void *)(uintptr_t)GAME(PARTY_AT), 0, 0x60);
    put64(GAME(0x1f90530), GAME(RECORDS_AT)), put64(GAME(0x1dc1408), GAME(SAVE_AT));
    put64(GAME(0x1fefcb0), GAME(QUEUE_AT)), put64(GAME(INTERFACE_AT), GAME(0x1c55fe8));
    own_player();
    put8(record_at(0) + 0x12, 1), put64(list_at(0), 0x1000);
    for (unsigned e = 1; e < 4; e++)
        if (members_mask & 1u << e) member_in(e);
}
static void players_room(unsigned others) {
    coop_game_room(1, 1);
    for (unsigned s = 2; s < 2 + others; s++) member(s, 1), status(s, BOTH);
    steps(22);
    put64(GAME(CTRL + 0x10f0), GAME(INTERFACE_AT));
    steps(1);
}
static int read_player(unsigned station) {      // the game read an update of that player; 1: its own step was left out
    uint64_t o = object_at(station);
    Cpu reader = {0};
    reader.x[0] = o, reader.x[30] = GAME(0x3b00d8);
    return rt_coop_player_read(&reader);
}
static uint64_t arrives(unsigned station) {     // the object that the session made for that player
    uint64_t o = object_new(station, 0);
    put8(o + 0x64, 1);
    return o;
}
static uint64_t holder(unsigned e) { return coop_u64(coop_actor(in_entry(e)), 0x1c8); }
static void save_of(uint8_t *out) {
    memcpy(out, (void *)(uintptr_t)GAME(SAVE_AT), 0x1c000);
}

static void three_players(void) {
    static uint8_t before[0x1c000], after[0x1c000], data[3][0x748];
    int had = blocks;
    party_reset(1u << 1 | 1u << 2);             // two story members; the last entry is empty
    save_of(before);
    for (unsigned e = 1; e < 3; e++) memcpy(data[e], (void *)(uintptr_t)data_at(e), 0x748);
    players_room(3);
    CHECK(party.own_made == 1 && party.parts == 1 && party.updates, "this game's player: %d %d", party.own_made,
          party.parts);
    CHECK(held == 0xe, "entries held: %#x", held);
    for (unsigned s = 2; s <= 4; s++) {
        arrives(s);
        read_player(s);
    }
    steps(6);
    for (int i = 0; i < 12; i++) {
        for (unsigned s = 2; s <= 4; s++) read_player(s);
        steps(3);
    }
    CHECK(coop_players_shown() == 0x1c && party.built == 3, "shown %#x, %d built: %s", coop_players_shown(),
          party.built, logged);
    // the empty entry first, then from the last story member down, in the order of the stations
    CHECK(holder(3) == object_at(2) && holder(2) == object_at(3) && holder(1) == object_at(4), "who stands where");
    for (unsigned s = 2; s <= 4; s++) CHECK(!read_player(s) && owners(object_at(s)) == 2, "station %u's object", s);
    Cpu other = {0};
    other.x[0] = object_at(OWN_OBJECT), other.x[30] = GAME(0x3b00d8);
    CHECK(!rt_coop_player_read(&other) && !get8(object_at(OWN_OBJECT) + 0x1d8), "this game's own object was moved");

    // the Active Members screen closes: the game writes who stands in the party, which would be the other players
    for (unsigned e = 1; e < 4; e++) put64(list_at(e), 0xbad0 + e);
    steps(1);
    save_of(after);
    CHECK(!memcmp(before, after, sizeof after), "another player is in the save");
    // and a save is written before the next update
    for (unsigned e = 1; e < 4; e++) put64(list_at(e), 0xbad0 + e);
    rt_coop_save(&other);
    save_of(after);
    CHECK(!memcmp(before, after, sizeof after), "another player is in a save of the same frame");

    CHECK(!party.companions_made, "a companion was shown in an entry that a player holds");
    // one leaves: its entry's member is back, and the others are shown it as a companion; the other players stay
    member(3, 0);
    steps(12);
    CHECK(held == 0xa && coop_players_shown() == 0x14 && in_entry(2) && party.returned == 1,
          "one left: held %#x, shown %#x", held, coop_players_shown());
    CHECK(party.companions_made == 1 && holder(2) == object_at(COMPANION_OBJECT + 2) && party.told_companion == 1 &&
          !get8(object_at(COMPANION_OBJECT + 2) + 0x560), "its member as a companion: %s", logged);
    CHECK(!memcmp(data[2], (void *)(uintptr_t)data_at(2), 0x748) && get8(record_at(2) + 0x12) == 2, "its record");
    CHECK(party.yaw > 28.6f && party.yaw < 28.7f, "its heading: %f degrees", party.yaw);
    CHECK(strstr(game.told, "-3 "), "its station stays: '%s'", game.told);
    CHECK(!owners(object_at(3)) && party.unregistered == 1, "its object");

    // the room ends
    coop_game_room(0, 0);
    steps(15);
    CHECK(log_has("has ended after") && !held && !coop_players_shown(), "the end: %s", logged);
    CHECK(in_entry(1) && !holder(1) && !in_entry(3) && !get8(record_at(3) + 0x12), "the party after it");
    CHECK(!memcmp(data[1], (void *)(uintptr_t)data_at(1), 0x748), "the first member's record");
    CHECK(!party.parts && !coop_u64(coop_actor(in_entry(0)), 0x1c8) && !owners(object_at(OWN_OBJECT)) &&
          (int64_t)get64(object_at(OWN_OBJECT) - 0x10) < 0, "this game's own object is still there");
    save_of(after);
    CHECK(!memcmp(before, after, sizeof after), "the save's party list after it");
    CHECK(blocks == had, "%d blocks left", blocks - had);
}

static void one_request(void) {         // the game asks for the character itself when its looks came with a read
    party_reset(0);
    players_room(1);
    uint64_t o = arrives(2);
    put8(GAME(QUEUE_AT) + 0x40, 1);     // the game is busy: ours waits
    steps(2);
    CHECK(!read_player(2), "the first read in a ready entry");
    put8(o + 0x1a5d, 1), come(3, o);
    put8(GAME(QUEUE_AT) + 0x40, 0);
    for (int i = 0; i < 10; i++) read_player(2), steps(1);
    CHECK(!party.built && coop_players_shown() == 4, "built %d more", party.built);

    // another scene: the game builds its own party again, and the player comes back into it
    put32(entry_at(3) + 0xc, 0), own_player();
    steps(40);
    CHECK(party.built == 1 && coop_players_shown() == 4 && holder(3) == o, "after a change of scene: %d", party.built);
    CHECK(party.own_made == 1 && coop_u64(coop_actor(in_entry(0)), 0x1c8) == object_at(OWN_OBJECT), "its own object");

    // records of a mission's own state stay here, the others leave
    uint64_t record = GAME(NOTES + 0x700);
    Cpu queue = {0};
    queue.x[3] = record, queue.x[0] = 9;
    put32(record, 0x20306);
    CHECK(!rt_coop_record_queue(&queue) && queue.x[0] == 9, "a battle record was kept");
    put32(record, 0x10207);
    CHECK(rt_coop_record_queue(&queue) && !queue.x[0], "a mission's record left");
    coop_game_room(0, 0);
    steps(15);
    CHECK(log_has("has ended after"), "%s", logged);
    queue.x[0] = 9;
    CHECK(!rt_coop_record_queue(&queue) && queue.x[0] == 9 && !read_player(2), "a hook answered after the session");
}

static void other_looks(void) {
    party_reset(0);
    players_room(1);
    uint64_t o = arrives(2);
    for (int i = 0; i < 12; i++) read_player(2), steps(1);
    CHECK(party.built == 1 && coop_players_shown() == 4, "%s", logged);

    // this game's player: another character after a change of scene, then other gear, then another scene
    Cpu dress = {0};
    own_player(), steps(40);
    CHECK(!party.told_looks, "looks were told after a change of scene");
    put8(GAME(SAVE_AT + 0x200), 7);
    dress.x[0] = 1, rt_coop_player_dressed(&dress);     // a story member's gear
    own_player(), steps(40);
    CHECK(!party.told_looks, "a story member's gear was told as the player's");
    dress.x[0] = 0, rt_coop_player_dressed(&dress);
    steps(2);
    CHECK(!party.told_looks, "told before the character was built again");
    own_player(), steps(40);
    CHECK(party.told_looks == 1 && log_has("the others are told"), "told %d times", party.told_looks);
    own_player(), steps(40);
    CHECK(party.told_looks == 1, "told %d times", party.told_looks);

    // the other player: the game takes the character out, whose object goes first, and builds it again, all by itself
    for (int i = 0; i < 4; i++) read_player(2), steps(1);
    uint32_t old = in_entry(3);
    put8(data_at(3) + 0x100, 55), put8(o + 0x1a5d, (uint8_t)(get8(o + 0x1a5d) + 1));
    steps(1);
    put64(coop_actor(old) + 0x1c8, 0), put64(coop_actor(old) + 0x1d0, 0);
    steps(2);
    go(old);
    for (int i = 0; i < 6; i++) read_player(2), steps(1);
    CHECK(get8(data_at(3) + 0x100) == 55, "the player's new data were cleared");
    come(3, o);
    for (int i = 0; i < 10; i++) read_player(2), steps(1);
    CHECK(party.built == 1 && coop_players_shown() == 4 && holder(3) == o && in_entry(3) != old,
          "after other looks: %d built: %s", party.built, logged);

    // new looks while this game builds its party again: the game's own step waits until the entry is ready
    put32(entry_at(3) + 0xc, 0);
    CHECK(read_player(2), "a character for new looks was asked for into an empty world");
    place(3, 0);
    CHECK(read_player(2), "a character for new looks was asked for where somebody else stands");
    for (int i = 0; i < 40; i++) read_player(2), steps(1);
    CHECK(party.built == 2 && holder(3) == o && !read_player(2), "after it: %d built: %s", party.built, logged);
    coop_game_room(0, 0);
    steps(15);
    CHECK(log_has("has ended after"), "%s", logged);
}

static void interrupted(void) {
    // the room ends while this game's player is away from the world for good: the record is put back, nobody is built
    uint8_t data[0x748];
    party_reset(0xe);
    memcpy(data, (void *)(uintptr_t)data_at(3), sizeof data);
    players_room(1);
    arrives(2);
    for (int i = 0; i < 12; i++) read_player(2), steps(1);
    CHECK(coop_players_shown() == 4, "%s", logged);
    world(0);
    coop_game_room(0, 0);
    steps(50);
    CHECK(held == 8 && !party.returned, "given back outside the world");
    steps(60);
    CHECK(log_has("could not be given back in time") && !held && !party.returned &&
          !memcmp(data, (void *)(uintptr_t)data_at(3), sizeof data) && log_has("has ended after"), "late: %s", logged);

    // back at the title: that party is gone, and the one a loaded save brings is not touched
    party_reset(0xe);
    players_room(1);
    arrives(2);
    for (int i = 0; i < 12; i++) read_player(2), steps(1);
    CHECK(coop_players_shown() == 4 && held == 8, "%s", logged);
    world(0);
    held = 0;                           // party_slots_reset
    actor_gone(in_entry(0)), put32(entry_at(0) + 0xc, 0), put32(entry_at(3) + 0xc, 0);
    put8(data_at(3) + 0x100, 99), put8(record_at(3) + 0x12, 2);
    coop_game_room(0, 0);
    steps(5);
    CHECK(get8(data_at(3) + 0x100) == 99 && get8(record_at(3) + 0x12) == 2 && !party.returned, "the next save's party");
    CHECK(!held && log_has("has ended after"), "the title: %s", logged);
}

// ---- the owner's companions on another game
static void joined_room(unsigned self, unsigned others) {      // this game joins the host's room as `self`
    coop_game_room(1, self);
    for (unsigned s = 1; s <= 1 + others; s++)
        if (s != self) member(s, 1), status(s, BOTH);
    steps(40);
    put64(GAME(CTRL + 0x10f0), GAME(INTERFACE_AT));
    steps(1);
}
static uint64_t companion_arrives(unsigned station, unsigned entry) {   // the object of a companion of that game
    uint64_t o = GAME(OBJECTS_AT) + OBJECT_BYTES * (uint64_t)(8 + 4 * station + entry) + 0x20;
    memset((void *)(uintptr_t)(o - 0x20), 0, OBJECT_BYTES);
    put64(o, GAME(0x1c55b88)), put64(o + 8, o), put64(o + 0x10, o - 0x20), put64(o + 0x28, station);
    put8(o + 0x64, 1), put8(o + 0x1d8, (uint8_t)entry);
    return o;
}
static int read_object(uint64_t o) {
    Cpu reader = {0};
    reader.x[0] = o, reader.x[30] = GAME(0x3b00d8);
    return rt_coop_player_read(&reader);
}

static void companions(void) {
    static uint8_t before[0x1c000], after[0x1c000], data[4][0x748];
    int had = blocks;
    // two players: this game's own two story members go, the host's two companions stand in their entries
    party_reset(1u << 1 | 1u << 2);
    save_of(before);
    for (unsigned e = 1; e < 3; e++) memcpy(data[e], (void *)(uintptr_t)data_at(e), 0x748);
    joined_room(2, 1);
    CHECK(game.starts == 1 && party.own_made == 1, "joined: %s", logged);
    uint64_t c1 = companion_arrives(1, 1), c2 = companion_arrives(1, 2);
    CHECK(read_object(c1) && read_object(c2), "a companion's step was left in before it stands");
    uint64_t p1 = arrives(1);
    for (int i = 0; i < 14; i++) read_object(c1), read_object(c2), read_player(1), steps(3);
    CHECK(holder(1) == c1 && holder(2) == c2 && holder(3) == p1 && party.built == 3, "P2, C, C, P1: %d built: %s",
          party.built, logged);
    CHECK(held == 0xe && coop_players_shown() == 2, "held %#x, shown %#x", held, coop_players_shown());
    CHECK(log_has("the companion of station 1's entry 2 stands in party entry 2"), "%s", logged);
    // a companion's object names a story member here: it is the companion's, not another player's
    CHECK(get8(c1 + 0x1d8) == 1 && get8(p1 + 0x1d8) == 3, "the entries the objects were told");
    // another joiner's object that names an entry is no one's: only the owner has companions
    uint64_t stray = companion_arrives(3, 1);
    CHECK(read_object(stray) && owners(stray) == 1, "another joiner's companion was taken");

    // the Active Members screen closes: the save keeps this game's own members
    for (unsigned e = 1; e < 4; e++) put64(list_at(e), 0xbad0 + e);
    steps(1);
    save_of(after);
    CHECK(!memcmp(before, after, sizeof after), "a companion is in the save");

    // the room ends: this game's members come back, the save's list is as it was
    coop_game_room(0, 0);
    steps(30);
    CHECK(log_has("has ended after") && !held && !coop_players_shown(), "the end: %s", logged);
    CHECK(party.returned == 2 && !memcmp(data[1], (void *)(uintptr_t)data_at(1), 0x748) &&
          !memcmp(data[2], (void *)(uintptr_t)data_at(2), 0x748), "this game's members: %d back", party.returned);
    CHECK(!owners(c1) && !owners(c2) && !owners(p1), "an object is still held");
    save_of(after);
    CHECK(!memcmp(before, after, sizeof after), "the save's party list after it");
    CHECK(blocks == had, "%d blocks left", blocks - had);

    // three players: the owner holds entry 2 for the second joiner and shows one companion; here that companion keeps
    // entry 1 and the other joiner takes entry 2
    party_reset(1u << 1 | 1u << 2);
    joined_room(3, 2);
    c1 = companion_arrives(1, 1);
    read_object(c1);                    // the companion is seen first
    p1 = arrives(1);
    uint64_t p2 = arrives(2);
    for (int i = 0; i < 14; i++) read_object(c1), read_player(1), read_player(2), steps(3);
    CHECK(holder(1) == c1 && holder(2) == p2 && holder(3) == p1, "P3, C, P2, P1: %s", logged);
    CHECK(coop_players_shown() == 6, "shown %#x", coop_players_shown());

    // the owner leaves: its player and its companion go, this game's members come back
    member(1, 0);
    steps(30);
    CHECK(held == 4 && in_entry(1) && !holder(1) && in_entry(3) == 0 && holder(2) == p2, "the owner left: held %#x",
          held);
    coop_game_room(0, 0);
    steps(30);
    CHECK(log_has("has ended after") && !held, "the end: %s", logged);
}

static void owner_companions(void) {
    int had = blocks;
    party_reset(1u << 1 | 1u << 2);             // two companions; the joiner takes the empty last entry
    players_room(1);
    uint64_t p2 = arrives(2);
    for (int i = 0; i < 12; i++) read_player(2), steps(1);
    uint64_t c1 = object_at(COMPANION_OBJECT + 1), c2 = object_at(COMPANION_OBJECT + 2);
    CHECK(holder(3) == p2 && party.companions_made == 2 && holder(1) == c1 && holder(2) == c2, "shown: %s", logged);
    CHECK(get8(c1 + 0x1d8) == 1 && get8(c2 + 0x1d8) == 2 && owners(c1) == 2, "the companions' objects");
    CHECK(party.told_companion == 2 && !get8(c1 + 0x560) && !get8(c2 + 0x560), "their first data made a new version");
    int updates = party.updates;
    steps(1);
    CHECK(party.updates == updates + 3, "%d objects updated", party.updates - updates);

    // the main menu asks whether each member is free before it opens Active Members: the joiner's entry is, here
    Cpu menu = {0};
    menu.x[30] = GAME(0xf18f0), menu.x[0] = 0;
    CHECK(rt_coop_member_free(&menu) && menu.x[0] == 1, "the joiner's entry was not free on the owner");
    menu.x[30] = GAME(0xf1858), menu.x[0] = 7;
    CHECK(!rt_coop_member_free(&menu) && menu.x[0] == 7, "a companion's entry was answered");
    menu.x[30] = GAME(0x123456);
    CHECK(!rt_coop_member_free(&menu), "another caller was answered");

    // Active Members: another member stands in entry 1, as one character built again
    go(in_entry(1)), steps(3);
    put8(data_at(1), 77);
    member_in(1), put8(data_at(1), 77);
    steps(3);
    CHECK(party.companions_made == 2 && party.told_companion == 3 && get8(c1 + 0x560) == 1 && holder(1) == c1,
          "the new member: %d made, %d told: %s", party.companions_made, party.told_companion, logged);
    // a change of scene: the same member, another character
    put32(entry_at(2) + 0xc, 0), steps(2);
    CHECK(owners(c2) == 2, "a companion's object went in a change of scene");
    member_in(2), steps(2);
    CHECK(holder(2) == c2 && party.told_companion == 3, "after the change of scene");
    // the member of entry 2 leaves the party
    go(in_entry(2)), steps(3);
    put8(record_at(2) + 0x12, 0);
    steps(2);
    CHECK(!owners(c2) && log_has("party entry 2 shows no companion"), "a member that left: %s", logged);

    coop_game_room(0, 0);
    steps(15);
    // the characters that the game removed took their network parts with them; the one that stays has none
    CHECK(log_has("has ended after") && !owners(c1) && !holder(1) && !coop_u64(coop_actor(in_entry(1)), 0x1d8),
          "the end: %s", logged);
    CHECK(blocks == had, "%d blocks left", blocks - had);

    // on a joiner, the owner stops showing a companion: the session lets go of its object, the member comes back
    party_reset(1u << 1 | 1u << 2);
    joined_room(2, 1);
    uint64_t c = companion_arrives(1, 1), p1 = arrives(1);
    for (int i = 0; i < 14; i++) read_object(c), read_player(1), steps(3);
    CHECK(holder(1) == c && holder(3) == p1, "shown: %s", logged);
    Cpu asked = {0};
    asked.x[30] = GAME(0xf18f0);
    CHECK(!rt_coop_member_free(&asked), "a joiner opened Active Members for the owner's party");
    int returned = party.returned;
    control_release(&cpu, c - 0x20, 0);
    steps(20);
    CHECK(held == 8 && party.returned == returned + 1 && in_entry(1) && !holder(1) && !owners(c),
          "a companion no longer shown: held %#x: %s", held, logged);
    coop_game_room(0, 0);
    steps(30);
    CHECK(log_has("has ended after") && !held, "the end: %s", logged);
}

// The owner's clock and weather: the owner sends them to every other game in the session, again when they change and
// once a second; the others take them only from the owner, only once their player stands in the world, with the game's
// own routines, and only what differs.
static void world_state(void) {
    party_reset(0);
    memset(&sky, 0, sizeof sky);
    sky_is(8 * 60 + 30, 5);
    players_room(2);
    unsigned two = sent_world(2), three = sent_world(3);
    CHECK(two && three, "the owner sent no clock and weather: %u, %u", two, three);
    int w = 0;
    for (unsigned i = sent_count; i-- > 0 && !w;)
        if (sent[i].station == 3 && sent[i].bytes[0] == DOMAIN_WORLD) w = (int)i + 1;
    CHECK(w && sent[w - 1].bytes[HEADER] == (510 & 0xff) && sent[w - 1].bytes[HEADER + 1] == 510 >> 8 &&
          sent[w - 1].bytes[HEADER + 2] == 5 && !sent[w - 1].bytes[HEADER + 3], "what the owner sent");
    steps(5);
    CHECK(sent_world(2) == two, "sent again before a second");
    steps(6);
    CHECK(sent_world(2) == two + 1 && sent_world(3) == three + 1, "not sent again after a second");
    sky_is(8 * 60 + 31, 5), steps(1);
    CHECK(sent_world(2) == two + 1, "a clock that runs on was sent at once");
    sky_is(8 * 60 + 31, 9), steps(1);
    CHECK(sent_world(2) == two + 2 && sent_world(3) == three + 2, "a new weather was not sent at once");
    sky_is(20 * 60, 9), steps(1);
    CHECK(sent_world(2) == two + 3, "a jump of the clock was not sent at once");
    world_says(2, 99, 100, 1), steps(2);
    CHECK(!sky.clock_sets && !sky.weather_sets && sky_minute() == 20 * 60, "the owner took another game's clock");
    CHECK(!sky.clock_sets && !sky.weather_sets, "the owner set its own clock or weather");
    coop_game_room(0, 0);
    steps(30);
    unsigned after = sent_world(2);
    steps(20);
    CHECK(sent_world(2) == after, "sent after the room ended");

    // a joiner, beside another joiner at station 3
    party_reset(0);
    memset(&sky, 0, sizeof sky);
    sky_is(20 * 60, 3);
    joined_room(2, 2);
    CHECK(!sent_world(1) && !sent_world(3), "a joiner sent a clock and weather");
    world_says(3, 5, 6 * 60, 7), steps(2);
    CHECK(!sky.clock_sets && !sky.weather_sets, "a joiner took the clock and weather of another joiner");
    world(0);
    world_says(1, 5, 8 * 60 + 30, 5), steps(3);
    CHECK(!sky.clock_sets && !sky.weather_sets, "set while the player was not in the world");
    world(1), steps(25);
    CHECK(sky_minute() == 8 * 60 + 30 && sky_weather() == 5 && sky.clock_sets == 1 && sky.weather_sets == 1,
          "the owner's clock and weather: %02u:%02u weather %u, %d and %d sets: %s", sky_minute() / 60,
          sky_minute() % 60, sky_weather(), sky.clock_sets, sky.weather_sets, logged);
    CHECK(log_has("takes the owner's clock weather (08:30, weather 5)"), "%s", logged);
    world_says(1, 6, 8 * 60 + 31, 5), steps(12);
    CHECK(sky.clock_sets == 1, "a clock a minute apart was set");
    world_says(1, 4, 23 * 60, 2), steps(12);
    CHECK(sky.clock_sets == 1 && sky.weather_sets == 1 && sky_weather() == 5, "an older message was taken");
    world_says(1, 7, 23 * 60 + 59, 0), steps(12);
    CHECK(sky.clock_sets == 2 && sky.weather_sets == 1 && sky_minute() == 23 * 60 + 59, "the clock round midnight, or "
          "a weather of none: %d, %d", sky.clock_sets, sky.weather_sets);
    world_says(1, 8, 0, 2), steps(12);
    CHECK(sky.clock_sets == 2, "a minute past midnight was set");
    // the game does not take it (as during a load): tried again once a second, not every update
    sky.refuse = 1;
    world_says(1, 9, 12 * 60, 4), steps(1);
    int sets = sky.weather_sets;
    steps(5);
    CHECK(sky.weather_sets == sets, "tried again within a second: %d", sky.weather_sets - sets);
    steps(6);
    CHECK(sky.weather_sets == sets + 1, "not tried again after a second");
    sky.refuse = 0, steps(11);
    CHECK(sky_minute() == 12 * 60 && sky_weather() == 4, "taken at last");
    coop_game_room(0, 0);
    steps(30);
    int at_end = sky.clock_sets + sky.weather_sets;
    world_says(1, 10, 3 * 60, 6), steps(20);
    CHECK(sky.clock_sets + sky.weather_sets == at_end && log_has("has ended after"), "taken after the end");
    // the helper: two minutes apart, the shorter way round midnight
    CHECK(!coop_world_clock_differs(10, 11) && coop_world_clock_differs(10, 12) && !coop_world_clock_differs(0, 1439) &&
          coop_world_clock_differs(1, 1439) && !coop_world_clock_differs(1440, 3), "the clock's distance");
}

// Travelling with the owner: a game that joins travels to where the owner is, once; the owner's fast travels from the
// map are made by the others too; each repeated by the owner until it is answered.
static void map_travel(uint32_t id, uint32_t from) {
    Cpu map = {0};
    map.x[0] = id, map.x[30] = GAME(from);
    rt_coop_map_travel(&map);
}
static void travel_with_owner(void) {
    party_reset(0);
    memset(&warp, 0, sizeof warp);
    warp.there = 1, warp.zone = 1101, warp.p[0] = 100, warp.p[1] = 5, warp.p[2] = -200, warp.facing = 90;
    map_travel(7, 0x562bd0);            // before the session: not the others' to make
    players_room(2);
    int at2 = sent_world_type(2, TYPE_PLACE), at3 = sent_world_type(3, TYPE_PLACE);
    CHECK(at2 && at3 && sent[at2 - 1].size == HEADER + 20, "the owner's place did not go to the joined games");
    uint32_t zone;
    float p[3], facing;
    memcpy(&zone, sent[at3 - 1].bytes + HEADER, 4), memcpy(p, sent[at3 - 1].bytes + HEADER + 4, 12);
    memcpy(&facing, sent[at3 - 1].bytes + HEADER + 16, 4);
    CHECK(zone == 1101 && p[0] == 100 && p[1] == 5 && p[2] == -200 && facing == 90, "the place sent");
    CHECK(!sent_world_type(2, TYPE_TRAVEL), "a fast travel from before the session was sent");
    world_message(2, TYPE_PLACE_HAVE, sent_sequence(at2) + 1, NULL, 0);     // not the one asked for
    world_message(2, TYPE_PLACE_HAVE, sent_sequence(at2), NULL, 0);
    steps(1);
    unsigned two = sent_count_of(2, TYPE_PLACE), three = sent_count_of(3, TYPE_PLACE);
    warp.p[0] = 150, steps(3);
    CHECK(sent_count_of(2, TYPE_PLACE) == two && sent_count_of(3, TYPE_PLACE) > three, "the place after one answer");
    at3 = sent_world_type(3, TYPE_PLACE);
    memcpy(p, sent[at3 - 1].bytes + HEADER + 4, 12);
    CHECK(p[0] == 150, "the place repeated is not the owner's of the moment");
    world_message(3, TYPE_PLACE_HAVE, sent_sequence(at3), NULL, 0);
    steps(3);
    unsigned now3 = sent_count_of(3, TYPE_PLACE);
    steps(5);
    CHECK(sent_count_of(3, TYPE_PLACE) == now3, "the place after both answered");
    // the owner's fast travel from its map, and one the map did not ask for
    map_travel(9, 0x123456), steps(2);
    CHECK(!sent_world_type(2, TYPE_TRAVEL), "a fast travel not made from the map was sent");
    map_travel(42, 0x562bd0), steps(1);
    int t2 = sent_world_type(2, TYPE_TRAVEL), t3 = sent_world_type(3, TYPE_TRAVEL);
    CHECK(t2 && t3 && sent[t2 - 1].bytes[HEADER] == 42 && !sent[t2 - 1].bytes[HEADER + 1], "the fast travel sent");
    CHECK(log_has("fast travel to skip travel 42 goes to the others"), "%s", logged);
    world_message(2, TYPE_TRAVEL_HAVE, sent_sequence(t2), NULL, 0);
    steps(1);
    unsigned tr2 = sent_count_of(2, TYPE_TRAVEL), tr3 = sent_count_of(3, TYPE_TRAVEL);
    steps(5);
    CHECK(sent_count_of(2, TYPE_TRAVEL) == tr2 && sent_count_of(3, TYPE_TRAVEL) > tr3, "the travel after one answer");
    // a station that leaves is not waited for
    member(3, 0), steps(30);
    unsigned left3 = sent_count_of(3, TYPE_TRAVEL);
    steps(5);
    CHECK(sent_count_of(3, TYPE_TRAVEL) == left3, "sent to a station that left");
    // the owner's game over: once its party is back in the world, the others travel to it again
    uint64_t over = GAME(WORLD_AT + 0x400);
    put64(GAME(0x1f91e30), over), put32(over + 8, 3), steps(2);
    unsigned places = sent_count_of(2, TYPE_PLACE);
    put32(over + 8, 4), steps(2);
    world(0), put32(over + 8, 0), steps(5);
    CHECK(sent_count_of(2, TYPE_PLACE) == places, "the place was sent before the party was back");
    warp.p[0] = 300, world(1), steps(25);
    int again = sent_world_type(2, TYPE_PLACE);
    memcpy(p, sent[again ? again - 1 : 0].bytes + HEADER + 4, 12);
    CHECK(sent_count_of(2, TYPE_PLACE) > places && sent_sequence(again) != sent_sequence(at2) && p[0] == 300 &&
          log_has("back after its game over"), "after the owner's game over: %s", logged);
    world_message(2, TYPE_PLACE_HAVE, sent_sequence(again), NULL, 0), steps(1);
    places = sent_count_of(2, TYPE_PLACE), steps(5);
    CHECK(sent_count_of(2, TYPE_PLACE) == places, "the place after its answer");
    put32(over + 8, 3), steps(2), world(0), steps(3), world(1), steps(25);
    CHECK(sent_count_of(2, TYPE_PLACE) == places, "sent after the party was only down");
    put64(GAME(0x1f91e30), 0);
    coop_game_room(0, 0);
    steps(30);

    // a joiner beside another joiner at station 3
    party_reset(0);
    memset(&warp, 0, sizeof warp);
    warp.there = 1;
    joined_room(2, 2);
    uint8_t place[20];
    uint32_t z = 1101;
    float at[4] = {100, 5, -200, 90};
    memcpy(place, &z, 4), memcpy(place + 4, at, 16);
    world_message(3, TYPE_PLACE, 10, place, sizeof place), steps(3);
    CHECK(!warp.requests, "a joiner travelled to another joiner");
    world(0);
    world_message(1, TYPE_PLACE, 10, place, sizeof place), steps(3);
    CHECK(!warp.requests && !sent_world_type(1, TYPE_PLACE_HAVE), "travelled while out of the world");
    warp.refuse = 1, world(1), steps(25);
    CHECK(!warp.requests && !sent_world_type(1, TYPE_PLACE_HAVE), "answered a travel that was refused");
    warp.refuse = 0, steps(1);
    int have = sent_world_type(1, TYPE_PLACE_HAVE);
    CHECK(warp.requests == 1 && warp.asked_zone == 1101 && warp.asked_p[0] == 100 && warp.asked_p[2] == -200 &&
          warp.asked_facing == 90 && have && sent_sequence(have) == 10, "the travel to the owner: %d requests: %s",
          warp.requests, logged);
    CHECK(log_has("travels to the owner, zone 1101 at 100.0 5.0 -200.0"), "%s", logged);
    world_message(1, TYPE_PLACE, 10, place, sizeof place), steps(3);
    CHECK(warp.requests == 1 && sent_count_of(1, TYPE_PLACE_HAVE) == 2, "a repeated place: travelled again or not "
          "answered");
    // the owner's fast travels
    uint8_t id[4] = {42, 0, 0, 0};
    world_message(3, TYPE_TRAVEL, 20, id, 4), steps(2);
    CHECK(!warp.skips, "a joiner followed another joiner's fast travel");
    world_message(1, TYPE_TRAVEL, 20, id, 4), steps(2);
    have = sent_world_type(1, TYPE_TRAVEL_HAVE);
    CHECK(warp.skips == 1 && warp.skip == 42 && have && sent_sequence(have) == 20, "the owner's fast travel");
    world_message(1, TYPE_TRAVEL, 20, id, 4), steps(2);
    CHECK(warp.skips == 1 && sent_count_of(1, TYPE_TRAVEL_HAVE) == 2, "a repeated fast travel");
    id[0] = 43;
    world_message(1, TYPE_TRAVEL, 19, id, 4), steps(2);
    CHECK(warp.skips == 1, "an older fast travel was made");
    uint8_t none[4] = {0, 0, 1, 0};     // a skip travel id no game has
    world_message(1, TYPE_TRAVEL, 21, none, 4), steps(2);
    have = sent_world_type(1, TYPE_TRAVEL_HAVE);
    CHECK(warp.skips == 1 && sent_sequence(have) == 21, "a fast travel this game cannot make was not answered");
    world_message(1, TYPE_TRAVEL, 22, id, 4), steps(2);
    CHECK(warp.skips == 2 && warp.skip == 43, "the next fast travel");
    // a newer place, as after the owner's game over: travelled to again, once
    at[0] = 300, memcpy(place + 4, at, 16);
    world_message(1, TYPE_PLACE, 30, place, sizeof place), steps(2);
    have = sent_world_type(1, TYPE_PLACE_HAVE);
    CHECK(warp.requests == 2 && warp.asked_p[0] == 300 && sent_sequence(have) == 30, "a newer place: %d requests",
          warp.requests);
    world_message(1, TYPE_PLACE, 30, place, sizeof place), steps(2);
    CHECK(warp.requests == 2, "the newer place again");
    // a place that waits, and then a fast travel of the owner's, which takes this game past it
    warp.refuse = 1;
    world_message(1, TYPE_PLACE, 40, place, sizeof place), steps(2);
    warp.refuse = 0, id[0] = 44;
    world_message(1, TYPE_TRAVEL, 41, id, 4), steps(2);
    world_message(1, TYPE_PLACE, 40, place, sizeof place), steps(2);
    have = sent_world_type(1, TYPE_PLACE_HAVE);
    CHECK(warp.skips == 3 && warp.requests == 2 && sent_sequence(have) == 40, "a place after a fast travel: %d, %d",
          warp.skips, warp.requests);
    coop_game_room(0, 0);
    steps(30);
    world_message(1, TYPE_TRAVEL, 23, id, 4), steps(5);
    CHECK(warp.skips == 3 && log_has("has ended after"), "a fast travel after the end");
}

// Lifts: each game tells the others where its platforms rest and how many rides of its own began and ended; a resting
// platform takes another game's place when that ride reached its model, rides too when it did not, and a joiner takes
// the owner's place once, when it first sees it.
static void lift_updates(unsigned n) {
    while (n--) lift_update(), step(100);
}
static void lifts(void) {
    // the owner, with joiners at stations 2 and 3
    party_reset(0);
    lift_is(1, COOP_LIFT_B);
    players_room(2);
    lift_updates(2);
    CoopLift p;
    CHECK(lift_told(2, &p) && lift_told(3, &p) && p.key == 1 && p.place == COOP_LIFT_B && !p.starts && !p.rides,
          "what the owner told of its lift");
    unsigned told = sent_count_of(2, TYPE_LIFTS);
    lift_updates(5);
    CHECK(sent_count_of(2, TYPE_LIFTS) == told, "told again within a second");
    lift_updates(6);
    CHECK(sent_count_of(2, TYPE_LIFTS) == told + 1, "not told again after a second");
    // first sight of a joiner's lift elsewhere: the owner's does not change
    lifts_say(2, 10, 1, COOP_LIFT_A, 0, 0), lift_updates(3);
    CHECK(!lift.flags && get64(platform() + 0x138) == GAME(0x38ff54), "the owner took a joiner's place");
    // station 2 rides from A to B, and the game carries it to this model: nothing, the two rest in one place
    lifts_say(2, 11, 1, COOP_LIFT_BUSY, 1, 0), lift.model = 0, lift_updates(10);
    lift.model = COOP_LIFT_B, lifts_say(2, 12, 1, COOP_LIFT_B, 1, 1), lift_updates(3);
    CHECK(!lift.flags && get8(platform() + 0x150) == 0 && get8(platform() + 0x151) == 0, "a ride to this place");
    // and back to A, carried to this model: this platform takes the place, with the model's arrival
    lifts_say(2, 13, 1, COOP_LIFT_BUSY, 2, 1), lift.model = 0, lift_updates(10);
    lift.model = COOP_LIFT_A, lifts_say(2, 14, 1, COOP_LIFT_A, 2, 2), lift_updates(2);
    CHECK(lift.flags == 1 && lift.flag_index == 1 + 0x9c19 && lift.flag_value == 0 &&
          get64(platform() + 0x138) == GAME(0x390664) && lift.arrivals == 1 && lift.arrived == 1 &&
          log_has("this platform takes the place"), "a carried ride: %d flags, %d arrivals: %s", lift.flags,
          lift.arrivals, logged);
    lift_rests(COOP_LIFT_A), lift_updates(12);
    CHECK(lift.flags == 1 && lift_told(2, &p) && p.place == COOP_LIFT_A && !p.starts && !p.rides,
          "a place taken is no ride of this game's: %u %u %u", p.place, p.starts, p.rides);
    // station 2 rides to B and the game does not carry it: this platform rides too, by its request byte
    lifts_say(2, 15, 1, COOP_LIFT_BUSY, 3, 2), lift_updates(3);
    CHECK(!get8(platform() + 0x151), "rode before the grace");
    lift_updates(6);
    CHECK(get8(platform() + 0x151) == 1 && log_has("this platform rides too"), "not carried: no ride of its own");
    put8(platform() + 0x151, 0), put64(platform() + 0x138, GAME(0x390a4c)), lift.model = 0, lift_updates(3);
    lifts_say(2, 16, 1, COOP_LIFT_B, 3, 3), lift.model = COOP_LIFT_B, lift_rests(COOP_LIFT_B), lift_updates(12);
    CHECK(lift_told(2, &p) && p.place == COOP_LIFT_B && !p.starts && !p.rides && lift.flags == 1,
          "a ride for another game's ride was counted: %u %u", p.starts, p.rides);
    // this game's own ride is counted
    put64(platform() + 0x138, GAME(0x39081c)), lift.model = 0, lift_updates(1);
    put64(platform() + 0x138, GAME(0x390da0)), lift_updates(2);
    CHECK(lift_told(2, &p) && p.place == COOP_LIFT_BUSY && p.starts == 1 && !p.rides, "its own ride began: %u %u",
          p.place, p.starts);
    lift.model = COOP_LIFT_A, lift_rests(COOP_LIFT_A), lift_updates(2);
    CHECK(lift_told(3, &p) && p.place == COOP_LIFT_A && p.starts == 1 && p.rides == 1, "its own ride ended: %u %u",
          p.starts, p.rides);
    // a request while this model rides another game's ride (both pressed): cleared
    put8(platform() + 0x151, 1), lift.model = 0, lift_update();
    CHECK(!get8(platform() + 0x151) && log_has("is cleared"), "a request while the model rides");
    put8(platform() + 0x151, 1), lift.model = COOP_LIFT_A, lift_update();
    CHECK(get8(platform() + 0x151) == 1, "the game's own request was cleared");
    put8(platform() + 0x151, 0);
    // a station that left is forgotten
    int flags = lift.flags;
    member(2, 0), lift_updates(30);
    lifts_say(2, 20, 1, COOP_LIFT_B, 9, 9), lift_updates(5);
    CHECK(lift.flags == flags && !get8(platform() + 0x151), "a station that left");
    coop_game_room(0, 0);
    steps(30);
    told = sent_count_of(3, TYPE_LIFTS);
    lifts_say(3, 30, 1, COOP_LIFT_B, 9, 9), lift_updates(20);
    CHECK(sent_count_of(3, TYPE_LIFTS) == told && lift.flags == flags, "lifts after the end");

    // a joiner at 2, beside a joiner at 3: the owner's place at first sight, the other joiner's not
    party_reset(0);
    lift_is(1, COOP_LIFT_B);
    joined_room(2, 2);
    lifts_say(3, 5, 1, COOP_LIFT_A, 4, 4), lift_updates(3);
    CHECK(!lift.flags, "a joiner took another joiner's place at first sight");
    lifts_say(1, 5, 1, COOP_LIFT_A, 7, 7), lift_updates(2);
    CHECK(lift.flags == 1 && lift.flag_value == 0 && !lift.arrivals && get64(platform() + 0x138) == GAME(0x390664),
          "the joiner did not take the owner's place: %d", lift.flags);
    lift_rests(COOP_LIFT_A), lift.model = COOP_LIFT_A, lift_updates(5);
    lifts_say(1, 4, 1, COOP_LIFT_B, 6, 8), lift_updates(5);
    CHECK(lift.flags == 1, "an older message was taken");
    CHECK(lift_told(1, &p) && lift_told(3, &p) && p.place == COOP_LIFT_A, "the joiner told its lift");
    // its area unloads: the lift is told as gone once
    told = sent_count_of(1, TYPE_LIFTS);
    steps(50);
    unsigned gone = sent_count_of(1, TYPE_LIFTS);
    int at = sent_world_type(1, TYPE_LIFTS);
    CHECK(gone > told && gone <= told + 6 && sent[at - 1].size == HEADER, "a lift that is gone: %u after %u", gone,
          told);
    steps(30);
    CHECK(sent_count_of(1, TYPE_LIFTS) == gone, "nothing told again without lifts");
    coop_game_room(0, 0);
    steps(30);

    // the pure rules
    CHECK(coop_lift_take(1, 0, 0, 0, 1, 1, 1) == COOP_LIFT_TAKE_TAKE && coop_lift_take(0, 0, 0, 0, 1, 1, 1) ==
          COOP_LIFT_TAKE_NOTE && coop_lift_take(1, 0, 0, 0, 0, 1, 1) == COOP_LIFT_TAKE_WAIT &&
          coop_lift_take(0, 1, 3, 3, 1, 1, 1) == COOP_LIFT_TAKE_NOTE && coop_lift_take(0, 1, 3, 4, 1, 1, 0) ==
          COOP_LIFT_TAKE_NOTE, "coop_lift_take");
    CHECK(coop_lift_ended(1, 1, 1) == COOP_LIFT_NOTHING && coop_lift_ended(1, 2, 2) == COOP_LIFT_SETUP &&
          coop_lift_ended(1, 2, 1) == COOP_LIFT_RIDE && coop_lift_ended(1, 2, 3) == COOP_LIFT_WAIT &&
          coop_lift_begun(3, 1, 1) == COOP_LIFT_NOTHING && coop_lift_begun(1, 1, 0) == COOP_LIFT_NOTHING,
          "coop_lift_ended, coop_lift_begun");
}

static unsigned foe_shared(uint64_t actor) { return get64(actor + 0x1c8) && get64(actor + 0x1d8); }
static void enemies(void) {
    // the owner: two enemies stood before the session, the nearer one is shared first
    party_reset(0);
    foes_reset();
    cpu.sp = GAME(FOES_AT + 0x5f000);         // the game's stack, for the arguments a call takes there
    unsigned network;
    CHECK(!foe_spawn(&network, 0x384bac) && !network, "a spawn without a session");
    CHECK(!foe_placement(0x382aac), "a placement held without a session");
    uint64_t farther = foe_body(4027, 45, 900, 300, 0), nearer = foe_body(4025, 39, 700, 10, 0);
    foe_spawned(farther, 7, 3, 100), foe_spawned(nearer, 7, 4, 120);
    uint64_t lost = foe_body(4032, 43, 600, 5, 0);
    Cpu at = {0};
    at.x[0] = 4032, at.x[1] = 100, at.x[30] = GAME(0x384000);         // made by another caller: not noted
    rt_coop_enemy_body(&at);
    at.x[0] = lost, at.x[1] = 1, at.x[2] = 1, at.x[3] = 4032, at.x[30] = GAME(0x384bcc);
    rt_coop_enemy_placed(&at);
    players_room(2);
    put8(GAME(CTRL + 0x10e8), 1);
    steps(1);
    CHECK(foe.made == 1 && foe_shared(nearer) && !foe_shared(farther) && !foe_shared(lost), "the nearer enemy first");
    CHECK(!foe_placement(0x382aac), "the owner's placement was held");
    uint32_t handle = (uint32_t)get64(nearer + 0x130);
    CHECK(foe.made_args[1] == get64(GAME(0x1f97dbc)) % 0x100000000ull && foe.made_args[2] == 7 &&
          foe.made_args[3] == 4 && foe.made_args[4] == 4025 && foe.made_args[7] == 120 && foe.made_stack[0] == 39 &&
          foe.made_stack[1] == (handle & 0x7ffff), "the object's call: placement %llu %llu enemy %llu scale %llu "
          "level %llu token %llx", (unsigned long long)foe.made_args[2], (unsigned long long)foe.made_args[3],
          (unsigned long long)foe.made_args[4], (unsigned long long)foe.made_args[7],
          (unsigned long long)foe.made_stack[0], (unsigned long long)foe.made_stack[1]);
    float place[3];
    memcpy(place, (void *)(uintptr_t)foe.made_args[5], 12);
    CHECK(place[0] == 10 && place[2] == 0, "the place given");
    steps(1);
    CHECK(foe.made == 2 && foe_shared(farther) && !foe_shared(lost),
          "the farther one next, not one that was not noted");
    unsigned updates = foe.updates;
    steps(3);
    CHECK(foe.updates == updates + 6, "each shared object is updated each step: %u", foe.updates - updates);
    steps(2);
    CHECK(foe.made == 2, "an object asked for again");
    // a spawn while the session is up: the network argument, unless the game's byte says it would make nothing
    CHECK(!foe_spawn(&network, 0x384bac) && network == 1, "the owner's spawn without the network argument");
    CHECK(!foe_spawn(&network, 0x385358) && !network, "another caller's spawn was changed");
    put8(GAME(CTRL + 0x10e8), 0);
    CHECK(!foe_spawn(&network, 0x384bac) && !network, "a network spawn the game would refuse");
    put8(GAME(CTRL + 0x10e8), 1);
    uint64_t made = foe_body(4032, 43, 600, 50, 0), object = foe_object(foe.objects++, 0x1000000000099ull, 1, 1, 4032,
                                                                        43);
    put64(made + 0x1c8, object), put64(made + 0x1d0, object - 0x20), put64(made + 0x1d8, 1);
    foe_spawned(made, 2, 2, 100);
    updates = foe.updates, steps(1);
    CHECK(foe.updates == updates + 3, "a network spawn's object is not updated: %u", foe.updates - updates);
    // the game removed an object: it is updated no more
    put64(nearer + 0x1c8, 0), put64(nearer + 0x1d0, 0);
    steps(1), updates = foe.updates, steps(1);
    CHECK(foe.updates == updates + 2, "a removed object was updated");
    // the end: each enemy keeps its body and loses its object (the players' end takes its own player's part)
    unsigned parts = foe.parts_gone;
    coop_game_room(0, 0);
    steps(30);
    CHECK(!get64(farther + 0x1c8) && !get64(farther + 0x1d8) && !get64(made + 0x1c8) && foe.demoted == 2 &&
          foe.parts_gone == parts + 3 && !foe.retired && log_has("2 enemies of this game's keep their bodies"),
          "the owner's end: %u demoted, %u parts gone: %s", foe.demoted, foe.parts_gone, logged);
    CHECK(!foe_spawn(&network, 0x384bac) && !network, "a spawn after the end");

    // a joining game: its own enemies give way, its placements make none, the owner's are built from their objects
    party_reset(0);
    foes_reset();
    uint64_t own = foe_body(4025, 40, 700, 0, 0);
    foe_spawned(own, 7, 4, 100);
    joined_room(2, 1);
    put8(GAME(CTRL + 0x10e8), 0);
    steps(1);
    CHECK(!coop_actor((uint32_t)get64(own + 0x130)) && foe.retired >= 1 && log_has("give way to the owner's"),
          "the joining game's own enemy stayed");
    unsigned retired = foe.retired;
    CHECK(foe_placement(0x382aac), "a joining game's placement spawned during the session");
    CHECK(!foe_placement(0x382000), "another caller's placement update was held");
    CHECK(!foe_spawn(&network, 0x384bac) && !network, "a joining game's spawn was changed");
    uint64_t o1 = foe_object(0, 0x1000000000001ull, 1, 0, 4027, 45), o2 = foe_object(1, 0x1000000000002ull, 1, 0, 4032,
                                                                                     43);
    uint64_t mine = foe_object(2, 0x2000000000001ull, 2, 1, 4032, 43);
    foe.objects = 3;
    foe_read(o1, 0x3b00d8), foe_read(o2, 0x3b00d8), foe_read(mine, 0x3b00d8), foe_read(o1, 0x3b00d8);
    foe_read(foe_object(3, 0x1000000000003ull, 1, 0, 4032, 43), 0x3b0000);         // another caller: not noted
    foe.objects = 4;
    steps(1);
    CHECK(!foe.built, "a copy built before its object arrived");
    foe_arrived(o1), foe_arrived(o2), foe_arrived(foe_object_at(3));
    steps(1);
    CHECK(foe.built == 2 && log_has("the owner's enemy 4027 (level 45) is shown here"), "the copies: %u", foe.built);
    uint32_t copy = get32(foe_list() + 0xe40 + 8ull * get8(foe_list() + 0xe46));
    CHECK(get64(coop_actor(copy) + 0x1c8) == o2, "the last copy is not tied to its object");
    steps(3);
    CHECK(foe.built == 2, "a copy built twice");
    // a copy that goes while this game's world stays is not built again; after a change of scene it is
    actor_gone(copy), steps(2);
    CHECK(foe.built == 2, "a copy the game removed was built again");
    own_player(), steps(40);
    CHECK(foe.built == 3, "a copy was not built again in a new world");
    // no room in the game's list: none is built
    put32(foe_list() + 0x108c, 0);
    uint64_t o3 = foe_object(4, 0x1000000000004ull, 1, 0, 4032, 43);
    foe.objects = 5, foe_arrived(o3), foe_read(o3, 0x3b00d8), steps(2);
    CHECK(foe.built == 3, "a copy built with a full list");
    put32(foe_list() + 0x108c, 10), steps(1);
    CHECK(foe.built == 4, "a copy not built when the list had room again");
    // the owner removed an object: its copy's entry goes, and it is not built
    memset((void *)(uintptr_t)(o1 - 0x20), 0, FOE_OBJECT_BYTES), steps(2);
    CHECK(foe.built == 4, "a removed enemy was built");
    // the end: the copies are retired
    coop_game_room(0, 0);
    steps(30);
    CHECK(foe.retired >= retired + 2 && log_has("copies of the owner's enemies retired"), "the joining game's end");
    CHECK(!foe_spawn(&network, 0x384bac), "a spawn refused after the end");
    CHECK(!foe_placement(0x382aac), "a joining game's placement held after the end");
    foe.on = 0;
}

int main(void) {
#ifdef _WIN32
    void *at = VirtualAlloc((void *)(uintptr_t)MOD_MAIN_BASE, GUEST_BYTES, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void *at = mmap((void *)(uintptr_t)MOD_MAIN_BASE, GUEST_BYTES, PROT_READ | PROT_WRITE,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
#endif
    if (at != (void *)(uintptr_t)MOD_MAIN_BASE) {
        printf("no memory at the game's address\n");
        return 2;
    }
    game_setup();
    if (!coop_game_register("test")) return 2;
    CHECK(answer_rows == 16, "%d answer rows", answer_rows);
    no_room();
    story_members();
    travel_answers();
    host_of_three();
    joining();
    publishing();
    failing();
    too_much();
    three_players();
    other_looks();
    one_request();
    interrupted();
    companions();
    owner_companions();
    world_state();
    travel_with_owner();
    lifts();
    enemies();
    printf("coop_game_check: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
