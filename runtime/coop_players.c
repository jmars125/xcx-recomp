// The players of a co-op session in each other's world (coop_players.h, docs/sim-online/players.md).
#include "coop_players.h"

#include <math.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "coop_wire.h"

// The network object of a player (type 3), the online controller's interface to it, and a character.
#define OBJECT_VTABLE COOP_MAIN(0x1c55b88)
#define INTERFACE_VTABLE COOP_MAIN(0x1c55fe8)
#define CHARACTER_VTABLE COOP_MAIN(0x1c33200)
enum {
    CONTROLLER_ENVIRONMENT = 0x8, CONTROLLER_OWN_PASS = 0x10e9, CONTROLLER_INTERFACE = 0x10f0,
    CONTROLLER_COMMANDS = 0x83f8, ENVIRONMENT_COMMANDS = 0xc98,
    INTERFACE_EVENTS = 0x21,
    OBJECT_CONTROL = 0x10, OBJECT_STATION = 0x28, OBJECT_OWN = 0x30, OBJECT_STATE = 0x64, OBJECT_ENTRY = 0x1d8,
    OBJECT_POSTED = 0x1a50, OBJECT_ASKED = 0x1a5d, OBJECT_NO_DATA = 0x56a,
    ACTOR_SINE = 0x30, ACTOR_COSINE = 0x38, ACTOR_PLACE = 0x50, ACTOR_YAW = 0x64, ACTOR_TYPE = 0xb4, ACTOR_FLAGS = 0xd0,
    ACTOR_CLEANUP = 0xd6, ACTOR_HANDLE = 0x130, ACTOR_EQUIPMENT = 0x180, ACTOR_HOLDER = 0x1c8, ACTOR_NETWORK = 0x1d8,
    ACTOR_ENTRY = 0x28e,
    TYPE_CHARACTER = 2,
    MODE_PLAYER = 1, MODE_FOLLOWER = 2, MODE_OTHER = 0x20,    // RECORD_MODE
    FLAG_ACTIVE = 1u << 5, FLAG_REMOTE = 1u << 6, FLAG_GOING = 1u << 16,
};

// The party: four entries with the actors, four records with who they are, and the list that the save keeps.
#define PARTY COOP_MAIN(0x1df58d0)
#define RECORDS COOP_MAIN(0x1f90530)
#define SAVE COOP_MAIN(0x1dc1408)
enum {
    ENTRIES = PARTY_SLOTS,
    ENTRY_HANDLE = 0xc, ENTRY_SKELL = 0x10, ENTRY_ON_FOOT = 0x16, ENTRY_SIZE = 0x14,
    RECORD_MODE = 0x28 + 0x12, RECORD_SIZE = 0xb0, SECOND = 0x2e8, SECOND_SIZE = 0x18, SECOND_MODES = SECOND + 0x12,
    DATA = 0x510, DATA_SIZE = 0x748, DATA_SECOND = 0x348, DATA_STATE = 0x78,
    LIST = 0x1b5dc, LIST_SIZE = 8,
};

// The bodies of other games that stand in this game's party: each other player, at the index of its station, and on a
// game that is not the owner's, each of the owner's companions, after them at the index of the entry it has there.
enum { STATIONS = COOP_MAX_PEERS, BODIES = STATIONS + ENTRIES, BUILD_MS = 5000, LOOKS_SIZE = 0x348, WHO_SIZE = 0x40 };

enum {
    AWAY,           // no entry
    WANTED,         // the game knows the station: an entry is to be taken
    CLEARING,       // who stood in the entry was told to go
    READY,          // the entry is empty: the player is built once its object has arrived
    BUILDING,       // the game was asked to build the character
    SHOWN,
    LEAVING,        // the character was told to go, for good
    RETURNING,      // the story member was asked back
};
typedef struct {
    int state;
    unsigned station;                   // whose game it comes from
    unsigned from;                      // its entry in that game: 0 for the player, 1 to 3 for a companion
    unsigned entry;                     // 1 to 3; 0: none
    CoopPair object;                    // its object, with an owner's reference of ours
    uint32_t leaving[3];                // the actor that was told to go, and its two weapons
    uint32_t world;                     // the world the character was asked for in
    uint8_t asked;                      // the object's count of the game's own requests, when the entry was ready
    uint64_t since;
    int had;                            // a story member stood in the entry, and this is its record
    uint8_t data[DATA_SIZE], modes[3];
    uint8_t list[LIST_SIZE];            // the entry in the save's party list
} Body;

// Guest-visible memory for the calls.
typedef struct {
    uint8_t descriptor[0x60], data[DATA_SIZE], looks[LOOKS_SIZE];
    CoopPair out;
    uint64_t heap[2];
    float place[3];
    uint32_t handle;
} Scratch;

static Scratch *scratch;
static atomic_int on;                   // a session has begun: the hook looks further
static uint64_t thread, controller;
static unsigned own_station, owner_station;
static atomic_uint held_now;            // the entries held, for the main menu's question from any thread
static Body bodies[BODIES];             // [station] for a player, [STATIONS + entry] for a companion; 0 unused
#define BODY_EACH(b) for (Body *b = bodies + 1; b < bodies + BODIES; b++)
static Body *player_of(unsigned station) { return &bodies[station]; }
static Body *companion_of(unsigned entry) { return &bodies[STATIONS + entry]; }
// An object of this game's, tied to the character it stands for.
typedef struct {
    CoopPair object;
    uint32_t handle;                    // the character the object is tied to; 0: none
    int made;                           // its network part was made here
} Tie;
static Tie own;
static int dressed;                     // the game builds this game's player again with other gear
// On the owner's game: the objects of its companions, by party entry, and who each one was given as.
static struct {
    Tie tie;
    uint8_t who[WHO_SIZE];              // the start of the member's data when the object was given them
} companions[ENTRIES];
static uint32_t world;                  // counts the characters this game's player has had

int coop_players_register(void) {
    if (!scratch) scratch = mem_kernel_alloc(sizeof *scratch, 16);
    return scratch != NULL;
}

static void clear(void) {
    memset(bodies, 0, sizeof bodies);
    atomic_store(&held_now, 0);
    memset(&own, 0, sizeof own);
    memset(companions, 0, sizeof companions);
    dressed = 0;
    world = 0;
}
void coop_players_begin(uint64_t of, unsigned station, unsigned owner) {
    clear();
    controller = of;
    own_station = station;
    owner_station = owner;
    thread = plat_thread_id();
    atomic_store_explicit(&on, 1, memory_order_release);
}

// ---- the party
static uint32_t entry_handle(unsigned entry) { return coop_u32(PARTY, ENTRY_HANDLE + ENTRY_SIZE * entry); }
static uint64_t records(void) { return coop_u64(RECORDS, 0); }
static uint8_t record_mode(unsigned entry) { return coop_u8(records(), RECORD_MODE + RECORD_SIZE * entry); }
static uint8_t record_state(unsigned entry) { return coop_u8(records(), DATA + DATA_SIZE * entry + DATA_STATE); }
static int entry_empty(unsigned entry) {
    return !entry_handle(entry) && !record_mode(entry) && !record_state(entry) &&
           !coop_u32(PARTY, ENTRY_SKELL + ENTRY_SIZE * entry);
}

static unsigned entries_held(void) {
    unsigned mask = 0;
    BODY_EACH(b)
        if (b->entry) mask |= 1u << b->entry;
    return mask;
}
static void hold(void) {
    party_slot_hold(entries_held());
    atomic_store_explicit(&held_now, entries_held(), memory_order_release);
}

// Back at the title every entry is released (party_slots_reset): the party that the entries were taken from is gone,
// and another save's may come, so nothing is put back into it.
static int party_gone(void) { return entries_held() && !party_slots_reserved(); }

// A companion stands in the entry it has in the owner's game, so that what names a companion by its entry means the
// same one everywhere. A player, or a companion whose entry another body holds, takes the highest entry that nobody
// stands in, else the highest one with a story member; never this game's own, 0.
static unsigned entry_choose(const Body *b) {
    unsigned taken = 1 | entries_held();
    if (b->from && !(taken & 1u << b->from)) return b->from;
    for (int empty = 1; empty >= 0; empty--)
        for (unsigned e = ENTRIES - 1; e > 0; e--)
            if (!(taken & 1u << e) && (!empty || entry_empty(e))) return e;
    return 0;
}

static int entry_take(Body *p) {
    unsigned entry = entry_choose(p);
    uint64_t of = records(), save = coop_u64(SAVE, 0);
    if (!entry || !of || !save || !coop_read(of + DATA + DATA_SIZE * entry, p->data, DATA_SIZE) ||
        !coop_read(of + SECOND_MODES + SECOND_SIZE * entry, p->modes + 1, 2) ||
        !coop_read(save + LIST + LIST_SIZE * entry, p->list, LIST_SIZE))
        return 0;
    p->modes[0] = record_mode(entry);
    p->had = !entry_empty(entry);
    p->entry = entry;
    hold();
    return 1;
}

// The game writes the save's party list from who stands in the party when its Active Members screen closes. Another
// game's player there would leave nobody in the list, so a held entry keeps the member it had, unless the player has
// put that member into another entry.
static void list_keep(void) {
    uint64_t list = coop_u64(SAVE, 0) + LIST;
    uint8_t now[ENTRIES][LIST_SIZE];
    if (!coop_read(list, now, sizeof now)) return;
    BODY_EACH(p) {
        if (!p->entry || !memcmp(now[p->entry], p->list, LIST_SIZE)) continue;
        int elsewhere = 0;
        for (unsigned e = 0; e < ENTRIES; e++)
            if (p->had && e != p->entry && !memcmp(now[e], p->list, LIST_SIZE)) elsewhere = 1;
        if (elsewhere) {
            memcpy(p->list, now[p->entry], LIST_SIZE);
            p->had = 0;
            continue;
        }
        memcpy((void *)(uintptr_t)(list + LIST_SIZE * p->entry), p->list, LIST_SIZE);
        memcpy(now[p->entry], p->list, LIST_SIZE);
        rt_log("coop: party entry %u keeps its member in the save", p->entry);
    }
}

// The game writes a save, by hand or by itself: perhaps after the Active Members screen closed and before the next
// update here.
void rt_coop_save(Cpu *c) {
    (void)c;
    if (!atomic_load_explicit(&on, memory_order_acquire)) return;
    if (thread != plat_thread_id()) rt_log("coop: a save on another thread: the party list is as it was last kept");
    else if (!party_gone()) list_keep();
}

// The main menu lets the player open Active Members only while every party member is free: a function (main+0xf17b8)
// asks it of each entry's character (main+0x1f8254, called from four places, one for each entry), and the menu greys
// the row when one says no. A character that another game drives is never free here: its state is that game's, and in
// a mission, where such characters stand, the main menu is not there. On the owner's game, who decides the party, the
// question about an entry that another game's body holds is answered "free"; on the others the row stays grey, and
// the other entries and every other caller get the game's own answer.
int rt_coop_member_free(Cpu *c) {
    static const uint32_t asked_from[ENTRIES] = {0xf180c, 0xf1858, 0xf18a4, 0xf18f0};
    if (!atomic_load_explicit(&on, memory_order_acquire) || own_station != owner_station) return 0;
    unsigned held = atomic_load_explicit(&held_now, memory_order_acquire);
    for (unsigned e = 1; e < ENTRIES; e++)
        if (c->x[30] == COOP_MAIN(asked_from[e]) && (held & 1u << e)) {
            c->x[0] = 1;
            return 1;
        }
    return 0;
}

// ---- the characters in an entry
// Tells the character that stands in the entry to go, with the game's own removal. 0 when it cannot go yet.
static int entry_clear(Cpu *c, Body *p) {
    uint32_t handle = entry_handle(p->entry);
    uint64_t actor = coop_actor(handle);
    uint16_t entry = 0;
    if (coop_u64(actor, 0) != CHARACTER_VTABLE || coop_u8(actor, ACTOR_TYPE) != TYPE_CHARACTER ||
        !coop_read(actor + ACTOR_ENTRY, &entry, sizeof entry) || entry != p->entry ||
        (coop_u32(actor, ACTOR_FLAGS) & FLAG_GOING))
        return 0;
    p->leaving[0] = handle;
    for (unsigned i = 0; i < 2; i++) p->leaving[1 + i] = coop_u32(actor, ACTOR_EQUIPMENT + 4 * i);
    coop_call(c, COOP_MAIN(0x1ef7e0), actor, 0, 0, 0, 0);
    return 1;
}
// The one told to go is gone with its weapons, and nobody else came. Another one that came is told to go too.
static int entry_cleared(Cpu *c, Body *p) {
    uint32_t handle = entry_handle(p->entry);
    if (handle && handle != p->leaving[0]) entry_clear(c, p);
    if (handle) return 0;
    for (unsigned i = 0; i < 3; i++)
        if (coop_actor(p->leaving[i])) return 0;
    if (record_mode(p->entry) || record_state(p->entry)) coop_call(c, COOP_MAIN(0x34c4f0), p->entry, 0, 0, 0, 0);
    return 1;
}

// The story member's record as it was, through the game's own setters.
static void record_restore(Cpu *c, Body *p) {
    uint64_t of = records(), data = coop_address(scratch->data);
    if (!of) return;
    memcpy(scratch->data, p->data, DATA_SIZE);
    coop_call(c, COOP_MAIN(0x34c380), p->entry, p->modes[0], data, 0, 0);
    coop_call(c, COOP_MAIN(0x34c4c0), p->entry, data + DATA_SECOND, 0, 0, 0);
    uint64_t second = of + SECOND + SECOND_SIZE * p->entry;
    coop_call(c, COOP_MAIN(0x346d84), second, p->modes[1], 0, 0, 0);
    coop_call(c, COOP_MAIN(0x346dc0), second, p->modes[2], 0, 0, 0);
}
// Asks the game to place the entry's story member, as it does after a fall, where this game's player stands.
static int member_return(Cpu *c, const Body *p, uint64_t actor) {
    float yaw;
    if (!coop_read(actor + ACTOR_PLACE, scratch->place, sizeof scratch->place) ||
        !coop_read(actor + ACTOR_YAW, &yaw, sizeof yaw) || !isfinite(yaw))
        return 0;
    __uint128_t v0 = c->v[0];
    uint32_t bits;
    yaw *= 57.29578f;       // in degrees, in s0
    memcpy(&bits, &yaw, sizeof bits);
    c->v[0] = bits;
    coop_call(c, COOP_MAIN(0x12be18), p->entry, coop_address(scratch->place), 0, 0, 0);
    c->v[0] = v0;
    return 1;
}

// ---- another player
static void object_drop(Cpu *c, CoopPair *object, int attached) {
    if (object->object && attached) {
        coop_call(c, COOP_MAIN(0x43e380), object->object, 0, 0, 0, 0);
        coop_call(c, COOP_MAIN(0xbae8b0), object->object, 0, 0, 0, 0);
    }
    coop_shared_release(c, object);
}

// Each player is in entry 0 of its own game, and so its object says: entry 0 here is this game's own player. The object
// is told the entry it was given before the game does anything with it.
static void entry_tell(Cpu *c, const Body *p) {
    int8_t entry = -1;
    if (coop_read(p->object.object + OBJECT_ENTRY, &entry, 1) && entry != (int)p->entry)
        coop_call(c, COOP_MAIN(0x43e4c0), p->object.object, p->entry, 0, 0, 0);
}

// The game's own command that builds a player's character from its object. The game's queues are empty first, so that
// nothing that is still waiting in them is about the same entry.
static int build(Cpu *c, Body *p) {
    uint64_t actors = coop_u64(COOP_MAIN(0x1fefcb0), 0);
    uint16_t state = 0;
    if (!p->object.object || !coop_read(p->object.object + OBJECT_STATE, &state, sizeof state) || !state || !actors ||
        coop_u32(actors, 0x40) || coop_u32(controller, CONTROLLER_COMMANDS) ||
        coop_u32(coop_u64(controller, CONTROLLER_ENVIRONMENT), ENVIRONMENT_COMMANDS))
        return 0;
    entry_tell(c, p);
    uint64_t x4 = c->x[4];
    c->x[4] = p->object.object;         // the fifth argument
    coop_call(c, COOP_MAIN(0x445f80), coop_u64(controller, CONTROLLER_INTERFACE), 0x4a, 3, 1, 0);
    c->x[4] = x4;
    return 1;
}

static void state_set(Body *p, int state) {
    p->state = state;
    p->since = plat_now_ms();
}

// A line of the log about a body: "the player of station 2 ...", "the companion of station 1's entry 2 ...".
static void tell(const Body *p, const char *fmt, ...) {
    char what[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(what, sizeof what, fmt, ap);
    va_end(ap);
    if (p->from) rt_log("coop: the companion of station %u's entry %u %s", p->station, p->from, what);
    else rt_log("coop: the player of station %u %s", p->station, what);
}

static void step(Cpu *c, Body *p) {
    if (p->state == WANTED) {
        if (!entry_take(p)) return;
        tell(p, "takes party entry %u%s", p->entry, p->had ? "; its member is away meanwhile" : "");
        state_set(p, CLEARING);
    }
    uint32_t handle = p->entry ? entry_handle(p->entry) : 0;
    uint64_t actor = coop_actor(handle);
    switch (p->state) {
    case CLEARING:
        if (!entry_cleared(c, p)) break;
        p->asked = coop_u8(p->object.object, OBJECT_ASKED);
        state_set(p, READY);
        break;
    case READY:
        if (actor && coop_u64(actor, ACTOR_HOLDER) == p->object.object && p->object.object) {
            p->world = world;
            state_set(p, BUILDING);             // the game built it itself
        } else if (handle) {
            state_set(p, CLEARING);             // the game built its party again
        } else if (coop_u8(p->object.object, OBJECT_ASKED) != p->asked || build(c, p)) {
            // After a read the game asks for the character itself when the player's looks have changed: one request is
            // enough, two would build the character twice at once.
            p->asked = coop_u8(p->object.object, OBJECT_ASKED);
            p->world = world;
            state_set(p, BUILDING);
        }
        break;
    case BUILDING:
    case SHOWN:
        if (coop_u8(p->object.object, OBJECT_ASKED) != p->asked) {
            // The player's looks have changed: the game takes this character out and builds the player again.
            p->asked = coop_u8(p->object.object, OBJECT_ASKED);
            p->leaving[0] = handle;
            tell(p, "looks different");
        }
        if (p->object.object && coop_u64(actor, ACTOR_HOLDER) == p->object.object) {
            p->world = world;
            if (p->state == BUILDING) {
                tell(p, "stands in party entry %u", p->entry);
                state_set(p, SHOWN);
            }
        } else if ((handle && handle != p->leaving[0]) || p->world != world) {
            // the game built its party again: somebody else is in the entry, or nobody
            tell(p, "is built again");
            p->leaving[0] = 0;
            state_set(p, CLEARING);
        }
        break;
    default:
        break;
    }
}

// The body whose object this is. A new object of another game is its player's when it names entry 0, which is where
// each game's own player stands, and one of the owner's companions when it names entry 1 to 3 and comes from the owner
// while this game is not the owner. NULL for anything else.
static Body *body_of(Cpu *c, uint64_t object, unsigned station) {
    BODY_EACH(b)
        if (b->object.object == object) return b;
    int8_t entry = -1;
    if (!coop_read(object + OBJECT_ENTRY, &entry, 1) || entry < 0 || entry >= ENTRIES ||
        (entry && (station != owner_station || own_station == owner_station)))
        return NULL;
    Body *b = entry ? companion_of((unsigned)entry) : player_of(station);
    if (b->object.object) return NULL;          // that body has its object: this one is no one's
    if (entry && b->state == AWAY) {            // the owner shows this companion: it gets the entry it has there
        b->station = station, b->from = (unsigned)entry;
        state_set(b, WANTED);
    }
    uint64_t control = coop_u64(object, OBJECT_CONTROL);
    if (b->state == AWAY || b->state >= LEAVING || !coop_shared_lock(c, control)) return NULL;
    b->object = (CoopPair){object, control};
    b->asked = coop_u8(object, OBJECT_ASKED);
    return b;
}

int rt_coop_player_read(Cpu *c) {
    if (!atomic_load_explicit(&on, memory_order_acquire) || thread != plat_thread_id()) return 0;
    uint64_t object = c->x[0], station = coop_u64(object, OBJECT_STATION);
    if (c->x[30] != COOP_MAIN(0x3b00d8) || coop_u64(object, 0) != OBJECT_VTABLE ||
        coop_u8(object, OBJECT_OWN) || !station || station > STATIONS || station == own_station)
        return 0;
    Body *p = body_of(c, object, (unsigned)station);
    if (!p || p->state < READY || p->state >= LEAVING) return 1;
    // Somebody else stands in the entry, or nobody any more: a change of scene here. A character built for new looks
    // now would leave that one behind; step() clears the entry and builds the body from the object as it then is.
    uint32_t handle = entry_handle(p->entry);
    if ((handle || p->state == SHOWN) && coop_u64(coop_actor(handle), ACTOR_HOLDER) != object) return 1;
    entry_tell(c, p);
    return 0;
}

// The records of category 1 are an online mission's own state, which its players share: flags, the clock, the weather
// and the mission's progress. Here each player has a story of its own, so they stay in the game that made them. The
// answer 0 is the one the game gives without a queue. The game queues records from many places; this only reads the
// record it is given and keeps nothing, so it needs no check of the thread.
int rt_coop_record_queue(Cpu *c) {
    uint32_t header = 0;
    if (!atomic_load_explicit(&on, memory_order_acquire) || !coop_read(c->x[3], &header, sizeof header) ||
        (header >> 16 & 7) != 1)
        return 0;
    c->x[0] = 0;
    return 1;
}

void coop_players_join(unsigned station) {
    if (station < 1 || station > STATIONS || station == own_station || player_of(station)->state != AWAY) return;
    player_of(station)->station = station;
    state_set(player_of(station), WANTED);
}

static void done(Cpu *c, Body *p, int attached) {
    object_drop(c, &p->object, attached);
    memset(p, 0, sizeof *p);
    hold();
}

static int leave(Cpu *c, Body *p, uint64_t actor, int attached) {
    if (!p->entry) {
        if (p->state != AWAY) done(c, p, attached);
        return 1;
    }
    if (!actor) return 0;
    uint32_t handle = entry_handle(p->entry);
    if (p->state < LEAVING) {
        // a character that was asked for comes: it is removed once it is there
        if (p->state == BUILDING && !handle && p->world == world && plat_now_ms() - p->since < BUILD_MS) return 0;
        if (p->state != CLEARING) p->leaving[0] = 0;
        state_set(p, LEAVING);
    }
    if (p->state == LEAVING) {
        if (!entry_cleared(c, p)) return 0;
        if (p->had) {
            record_restore(c, p);
            if (!member_return(c, p, actor)) return 0;
            state_set(p, RETURNING);
            return 0;
        }
    } else if (!coop_actor(handle)) {
        return 0;
    }
    rt_log("coop: party entry %u is %s again", p->entry, p->had ? "its member's" : "empty");
    done(c, p, attached);
    return 1;
}

static int body_leave(Cpu *c, Body *p, uint64_t actor, int attached, int late) {
    if (leave(c, p, actor, attached)) return 1;
    if (!late) return 0;
    rt_log("coop: party entry %u could not be given back in time: its record is as it was", p->entry);
    if (p->had) record_restore(c, p);
    else coop_call(c, COOP_MAIN(0x34c4f0), p->entry, 0, 0, 0, 0);
    done(c, p, attached);
    return 1;
}

// The station's player goes, and the companions that came from it.
int coop_players_leave(Cpu *c, unsigned station, uint64_t actor, int attached, int late) {
    if (party_gone()) {
        BODY_EACH(b) b->entry = 0;
    }
    int all = 1;
    BODY_EACH(b)
        if (b->station == station && b->state != AWAY && !body_leave(c, b, actor, attached, late)) all = 0;
    return all;
}

// ---- this game's player
// The game builds the player's character again when the gear changes. In a mission it then gives the object the
// player's data from the save (main+0x462c80), and the other games build the player again from them. Outside of one it
// leaves that out, so it is done here, once the new character is there. Not after a change of scene: the others would
// build the player again for nothing.
void rt_coop_player_dressed(Cpu *c) {
    if (atomic_load_explicit(&on, memory_order_acquire) && thread == plat_thread_id() && !(uint8_t)c->x[0])
        dressed = 1;
}
static void looks_tell(Cpu *c) {
    memset(scratch->looks, 0, sizeof scratch->looks);
    coop_call(c, COOP_MAIN(0xd5dc), coop_address(scratch->looks), 0, 0, 0, 0);
    coop_call(c, COOP_MAIN(0x34a700), coop_address(scratch->looks), 0, 0, 0, 0);
    scratch->out = own.object;
    coop_call(c, COOP_MAIN(0x449710), coop_u64(controller, CONTROLLER_INTERFACE), 3, coop_address(&scratch->out),
              coop_address(scratch->looks), 0);
    scratch->out = (CoopPair){0, 0};
    rt_log("coop: this game's player looks different: the others are told");
}

// The game's own function makes the object of the character in `entry`, with the descriptor an online mission gives for
// a member of its party: party entry, place, heading.
static int object_make(Cpu *c, CoopPair *to, unsigned entry, uint64_t actor) {
    uint64_t interface = coop_u64(controller, CONTROLLER_INTERFACE), out = coop_address(&scratch->out);
    float place[3], sine, cosine;
    if (coop_u64(interface, 0) != INTERFACE_VTABLE || !coop_read(actor + ACTOR_PLACE, place, sizeof place) ||
        !coop_read(actor + ACTOR_SINE, &sine, sizeof sine) || !coop_read(actor + ACTOR_COSINE, &cosine, sizeof cosine))
        return 0;
    float heading = atan2f(sine, cosine);
    int32_t number = (int32_t)entry;
    memset(scratch->descriptor, 0, sizeof scratch->descriptor);
    memcpy(scratch->descriptor + 8, &number, sizeof number);
    memcpy(scratch->descriptor + 0x10, place, sizeof place);
    memcpy(scratch->descriptor + 0x20, &heading, sizeof heading);
    scratch->descriptor[0x34] = 1;
    scratch->out = (CoopPair){0, 0};
    coop_call(c, COOP_MAIN(0x446720), interface, coop_address(scratch->descriptor), 0, 0, out);
    // the game gives a weak reference: ours is an owner's
    CoopPair made = scratch->out;
    if (coop_u64(made.object, 0) != OBJECT_VTABLE || !coop_shared_lock(c, made.control)) return 0;
    *to = made;
    coop_shared_unwatch(c, &scratch->out);
    return 1;
}

// Gives the character the network part that a mission's characters have, with the game's own steps.
static int network_part(Cpu *c, uint64_t actor, uint32_t handle) {
    uint64_t heap = coop_address(scratch->heap);
    coop_call(c, COOP_MAIN(0x352374), 0, 0, 0, 0, heap);
    uint64_t part = coop_call(c, COOP_MAIN(0x13e17f0), 0x70, heap, 0, 0, 0);
    if (!coop_pointer(part)) return 0;
    scratch->handle = handle;
    coop_call(c, COOP_MAIN(0x1fe93c), part, coop_address(&scratch->handle), 0, 0, 0);
    coop_call(c, COOP_MAIN(0x1ed56c), actor, 0, part, 0, 0);
    coop_call(c, COOP_MAIN(0x1feadc), part, 0, 0, 0, 0);
    return coop_u64(actor, ACTOR_NETWORK) == part;
}

// Ties the object to the character: from then on the character's own update tells the object what it does. The
// player's character is the active one, unless it rides; a companion's never is.
static int tie(Cpu *c, Tie *t, uint64_t actor, uint32_t handle, int player) {
    uint32_t flags = coop_u32(actor, ACTOR_FLAGS);
    int riding = !coop_u8(PARTY, ENTRY_ON_FOOT);
    if ((flags & (FLAG_REMOTE | FLAG_GOING)) || (player && !(flags & FLAG_ACTIVE) && !riding) ||
        (coop_u8(actor, ACTOR_CLEANUP) & 6) || coop_u64(actor, ACTOR_HOLDER) || coop_u64(actor, ACTOR_HOLDER + 8))
        return 0;
    t->made = !coop_u64(actor, ACTOR_NETWORK);
    if (t->made && !network_part(c, actor, handle)) return 0;
    coop_shared_watch(t->object);       // the character's reference is a weak one
    memcpy((void *)(uintptr_t)(actor + ACTOR_HOLDER), &t->object, sizeof t->object);
    if (t->handle) {                    // another character: the others get the whole object once more
        uint32_t none = 0;
        memcpy((void *)(uintptr_t)(t->object.object + OBJECT_POSTED), &none, sizeof none);
    }
    t->handle = handle;
    return 1;
}
static void untie(Cpu *c, Tie *t, uint64_t actor) {
    if (!t->handle || coop_u32(actor, ACTOR_HANDLE) != t->handle || coop_u64(actor, ACTOR_HOLDER) != t->object.object)
        return;
    if (t->made) coop_call(c, COOP_MAIN(0x1ed5c4), actor, 0, 0, 0, 0);      // the game's own removal of the part
    if (coop_u64(actor, ACTOR_HOLDER) == t->object.object) {
        CoopPair weak = t->object;
        memset((void *)(uintptr_t)(actor + ACTOR_HOLDER), 0, sizeof weak);
        coop_shared_unwatch(c, &weak);
    }
    t->handle = 0;
}

// The object's own update, which in a mission the online controller runs. It compares the state with the last one it
// posted an event for, and sends the whole object while they differ. It writes that word only together with the event,
// which only a mission posts, so it is written here.
static void object_update(Cpu *c, uint64_t object) {
    coop_call(c, COOP_MAIN(0x43e140), object, 0, 0, 0, 0);
    uint16_t state = 0;
    if (coop_read(object + OBJECT_STATE, &state, sizeof state) && coop_u32(object, OBJECT_POSTED) != state) {
        uint32_t posted = state;
        memcpy((void *)(uintptr_t)(object + OBJECT_POSTED), &posted, sizeof posted);
    }
}

// In an online mission the controller updates all objects itself.
static int objects_ours(void) {
    uint64_t interface = coop_u64(controller, CONTROLLER_INTERFACE);
    return interface && !coop_u8(controller, CONTROLLER_OWN_PASS) && !coop_u8(interface, INTERFACE_EVENTS);
}

static void own_update(Cpu *c, uint64_t actor) {
    if (!own.object.object) {
        if (!object_make(c, &own.object, 0, actor)) return;
        rt_log("coop: this game's player has its object, as station %u", own_station);
    }
    uint32_t handle = coop_u32(actor, ACTOR_HANDLE), had = own.handle;
    if (had != handle) {
        if (!tie(c, &own, actor, handle, 1)) return;
        if (had && dressed) looks_tell(c);
        dressed = 0;
        world++;
    }
    object_update(c, own.object.object);
}

// ---- the owner's companions
// A party entry shows a companion to the others when an AI member stands in it: not this game's player, not another
// game's, and not an entry that another player holds.
static uint64_t companion_actor(unsigned entry) {
    uint8_t mode = record_mode(entry);
    uint64_t actor = coop_actor(entry_handle(entry));
    uint16_t at = 0;
    if ((entries_held() & 1u << entry) || !(mode & MODE_FOLLOWER) || (mode & (MODE_PLAYER | MODE_OTHER)) ||
        coop_u64(actor, 0) != CHARACTER_VTABLE || coop_u8(actor, ACTOR_TYPE) != TYPE_CHARACTER ||
        !coop_read(actor + ACTOR_ENTRY, &at, sizeof at) || at != entry)
        return 0;
    return actor;
}

// Gives the object the member's data, through the game's setter, as the owner's own refresh (main+0x462c80) does for
// the player. The setter raises the data's version, which makes the other games build the character again, unless the
// object's byte "no data yet" is set; the object's making used that byte up for the player's data, which it copies, so
// it is set again for the first data, and the companion is built once.
static void companion_tell(Cpu *c, unsigned entry, int first) {
    uint64_t data = records() + DATA + DATA_SIZE * entry;
    if (first) *(volatile uint8_t *)(uintptr_t)(companions[entry].tie.object.object + OBJECT_NO_DATA) = 1;
    scratch->out = companions[entry].tie.object;
    uint64_t interface = coop_u64(controller, CONTROLLER_INTERFACE);
    coop_call(c, COOP_MAIN(0x449710), interface, 3, coop_address(&scratch->out), data, 0);
    scratch->out = (CoopPair){0, 0};
    coop_read(data, companions[entry].who, WHO_SIZE);
}

static void companion_drop(Cpu *c, unsigned entry, int attached) {
    Tie *t = &companions[entry].tie;
    if (!t->object.object) return;
    uint64_t actor = coop_actor(t->handle);
    if (actor) untie(c, t, actor);
    object_drop(c, &t->object, attached);
    memset(&companions[entry], 0, sizeof companions[entry]);
    rt_log("coop: party entry %u shows no companion to the others", entry);
}

static void companions_update(Cpu *c) {
    for (unsigned e = 1; e < ENTRIES; e++) {
        Tie *t = &companions[e].tie;
        uint64_t actor = companion_actor(e);
        if (!actor) {
            // the member left the party, or another player holds the entry; a change of scene leaves it empty a while
            if (t->object.object && (record_mode(e) & (MODE_OTHER | MODE_PLAYER) || !record_mode(e) ||
                                     (entries_held() & 1u << e)))
                companion_drop(c, e, 1);
            continue;
        }
        if (!t->object.object) {
            if (!object_make(c, &t->object, e, actor)) continue;
            companion_tell(c, e, 1);
            rt_log("coop: party entry %u shows its companion to the others", e);
        } else {
            uint8_t who[WHO_SIZE];
            uint64_t data = records() + DATA + DATA_SIZE * e;
            if (coop_read(data, who, WHO_SIZE) && memcmp(who, companions[e].who, WHO_SIZE)) {
                companion_tell(c, e, 0);        // another member stands in the entry
                rt_log("coop: party entry %u has another companion: the others are told", e);
            }
        }
        uint32_t handle = coop_u32(actor, ACTOR_HANDLE);
        if (t->handle != handle && !tie(c, t, actor, handle, 0)) continue;
        object_update(c, t->object.object);
    }
}

// ---- once per update
void coop_players_update(Cpu *c, uint64_t actor) {
    if (party_gone()) return;
    list_keep();
    if (!actor || !objects_ours()) return;
    own_update(c, actor);
    if (!own.handle) return;
    BODY_EACH(b) {
        // The owner no longer shows this companion: the session has let go of its object, which only ours holds now.
        if (b->from && b->object.object && (b->state >= LEAVING || coop_shared_owners(b->object) == 1)) {
            if (b->state < LEAVING) tell(b, "is no longer shown by its owner");
            body_leave(c, b, actor, 0, 0);
            continue;
        }
        if (b->state != AWAY) step(c, b);
    }
    // after the players have taken their entries, so that an entry a player takes is not shown as a companion first
    if (own_station == owner_station) companions_update(c);
}

int coop_players_end(Cpu *c, uint64_t actor, int attached, int late) {
    if (!atomic_load(&on)) return 1;
    int left = 0;
    if (!party_gone()) list_keep();
    for (unsigned s = 1; s <= STATIONS; s++)
        if (!coop_players_leave(c, s, actor, attached, late)) left = 1;
    if (left) return 0;
    for (unsigned e = 1; e < ENTRIES; e++) companion_drop(c, e, attached);
    if (own.object.object) {
        if (own.handle && !actor && !late && coop_actor(own.handle)) return 0;
        if (actor) untie(c, &own, actor);
        object_drop(c, &own.object, attached);
    }
    atomic_store(&on, 0);
    clear();
    return 1;
}

unsigned coop_players_shown(void) {
    unsigned shown = 0;
    for (unsigned s = 1; s <= STATIONS; s++)
        if (player_of(s)->state == SHOWN) shown |= 1u << s;
    return shown;
}
