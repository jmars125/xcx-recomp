// The room owner's enemies on the other games (coop_enemies.h, docs/sim-online/enemies.md).
//
// In an online mission the host's enemies are network objects of type 4, and the other games show copies of them. A
// placement spawn (main+0x384c60) takes that path when its network argument is set and a session is up: it creates the
// object through the interface (main+0x443de8), builds the body with a network part (main+0xfd4b4) and ties the
// two. In the open world every placement passes 0 there (main+0x384aa0 takes it from the placement's row), so each game
// makes its own enemies, and two games roll the same placement differently (one placement gave three of one enemy on
// one game and five of another on the other). So the owner's world is the shared one:
// - on the owner's game a placement's spawn gets the network argument while the session is up, and the objects of the
//   enemies it made are updated each frame, which the online controller does only in a mission (as for the players);
// - a game that joined spawns nothing from its own placements while the session is up, and builds a copy of each of the
//   owner's enemies whose object it has read, with the game's own builder (main+0x124360, what the game uses for a
//   mission's copies): it finds the object, builds the body with the object's enemy, scale and level, and enters it in
//   the list of remote enemies, which has room for 64 and takes the next one from a stack it does not check
//   (main+0x37dfec), so a copy is built only while that stack has one.
// The enemies that stood before the session were spawned locally. The owner gives each its object afterwards, nearest
// first, with the same call the network spawn makes (main+0x443de8), and the network part the network spawn's body
// gets.
// That call needs the placement each came from (bank, ordinal), its enemy and its scale, which only the spawn knows: so
// from the start of the game, while the co-op add-on is on, the spawns of placements are noted (main+0xfcc90 is told
// the enemy and its scale, main+0x384f70 the body and its placement).
// Hits, deaths and rewards across games are a later step; an enemy the owner removes is removed from the others by the
// game's own removal of its object.
#include "coop_enemies.h"

#include <math.h>
#include <stdatomic.h>
#include <string.h>

#include "coop_guest.h"
#include "coop_wire.h"

#define ENEMY_VTABLE COOP_MAIN(0x1c557f8)
enum {
    CONTROLLER_MEMBERS = 0x10e8, CONTROLLER_OWN_PASS = 0x10e9, CONTROLLER_INTERFACE = 0x10f0,
    INTERFACE_EVENTS = 0x21,
    OBJECT_CONTROL = 0x10, OBJECT_ID = 0x20, OBJECT_STATION = 0x28, OBJECT_OWN = 0x30, OBJECT_RECORD = 0x38,
    OBJECT_KEYS = 0x58, OBJECT_TOKEN = 0x60, OBJECT_STATE = 0x64, OBJECT_SCALE = 0x180, OBJECT_DATA = 0x21a,
    OBJECT_LEVEL = 0x21e, OBJECT_HAS_HP = 0x260, OBJECT_HP = 0x264, OBJECT_POSTED = 0x1788,
    RECORD_FLAGS = 0xc, RECORD_REMOVED = 2,
    ACTOR_SINE = 0x30, ACTOR_COSINE = 0x38, ACTOR_PLACE = 0x50, ACTOR_TYPE = 0xb4, ACTOR_FLAGS = 0xd0,
    ACTOR_CLEANUP = 0xd6, ACTOR_HANDLE = 0x130, ACTOR_HOLDER = 0x1c8, ACTOR_NETWORK = 0x1d8, ACTOR_BATTLE = 0x200,
    ACTOR_DATA = 0x28c, BATTLE_HP = 0x250, BATTLE_LEVEL = 0x3e3e,
    TYPE_ENEMY = 5, FLAG_REMOTE = 1u << 6,
    // the list of remote enemies: its nodes (a handle each), the last node's index, the free stack's count
    LIST_NODES = 0xe40, LIST_TAIL = 0xe46, LIST_FREE = 0x108c,
};

typedef struct {
    uint64_t id;                // the object's id
    uint32_t handle;            // the copy; 0: none yet
    uint32_t world;             // this game's player when it was built
} Copy;

// A body a placement spawned locally, and where it came from.
typedef struct {
    uint32_t handle, bank, ordinal, data, scale;
    int tried;                  // its object was asked for once: not again
} Spawned;

// Guest-visible memory for the calls.
typedef struct {
    uint8_t descriptor[0x30];
    CoopPair out;
    float place[4], turn[4];
    uint64_t heap[2];
    uint32_t handle;
} Scratch;

static Scratch *scratch;
static atomic_int on;
static uint64_t thread, controller;
static unsigned own_station, owner_station;
static uint32_t owned[COOP_ENEMIES_OWNED];      // the owner: handles of its enemies with objects
static unsigned owned_count;
static Copy copies[COOP_ENEMIES_COPIES];        // a joined game: the owner's enemies it has read
static unsigned lines, built;
// Noted from the start of the game, on the thread of the first spawn.
static atomic_int noting;
static uint32_t noting_thread, pending_data, pending_scale;
static Spawned spawned[COOP_ENEMIES_SPAWNED];
static unsigned promoted;
static int retired;                     // a joined game: its own enemies were retired

int coop_enemies_register(void) {
    if (!scratch) scratch = mem_kernel_alloc(sizeof *scratch, 16);
    if (scratch) atomic_store_explicit(&noting, 1, memory_order_release);
    return scratch != NULL;
}

void coop_enemies_begin(uint64_t of, unsigned self, unsigned owner) {
    memset(owned, 0, sizeof owned), memset(copies, 0, sizeof copies);
    owned_count = lines = built = promoted = 0;
    retired = 0;
    for (unsigned i = 0; i < COOP_ENEMIES_SPAWNED; i++) spawned[i].tried = 0;
    controller = of, own_station = self, owner_station = owner;
    thread = plat_thread_id();
    atomic_store_explicit(&on, 1, memory_order_release);
}

static int here(void) { return atomic_load_explicit(&on, memory_order_acquire) && thread == plat_thread_id(); }
static int owner(void) { return own_station == owner_station; }

// ---- the spawn
// A placement's update that spawns one of its enemies (main+0x383e40, called by main+0x382aa8 once the placement's
// spawn timer has run out): it takes the next waiting spawn off the placement's list before the spawn, and a spawn that
// makes no enemy loses it, so the placement would not spawn that enemy again after the session. On a game that joined
// the update does not run while the session is up, as when the game's own early returns there hold it: the timer stays
// run out, the waiting spawns stay on the list, and the update spawns them once the session is over.
int rt_coop_enemy_placement(Cpu *c) { return c->x[30] == COOP_MAIN(0x382aac) && here() && !owner(); }

int rt_coop_enemy_spawn(Cpu *c) {
    if (!here() || !owner() || c->x[30] != COOP_MAIN(0x384bac) || (uint32_t)c->x[6]) return 0;
    // With the argument set and the byte clear the spawn makes no enemy at all (main+0x384d78): it stays local then.
    if (coop_u8(controller, CONTROLLER_MEMBERS) == 1) c->x[6] = 1;
    return 0;
}

// The body factory, as the local spawn calls it (main+0x384ea8): the enemy and its scale of the body it makes.
void rt_coop_enemy_body(Cpu *c) {
    if (!atomic_load_explicit(&noting, memory_order_acquire) || c->x[30] != COOP_MAIN(0x384ea8)) return;
    if (!noting_thread) noting_thread = plat_thread_id();
    if (noting_thread != plat_thread_id()) return;
    pending_data = (uint32_t)c->x[0], pending_scale = (uint32_t)c->x[1];
}
static void note_spawned(uint64_t actor, uint32_t bank, uint32_t ordinal, uint32_t data) {
    uint16_t made = 0;
    if (noting_thread != plat_thread_id() || coop_u8(actor, ACTOR_TYPE) != TYPE_ENEMY ||
        !coop_read(actor + ACTOR_DATA, &made, sizeof made) || made != pending_data || made != data)
        return;
    Spawned *at = NULL;
    for (unsigned i = 0; i < COOP_ENEMIES_SPAWNED && !at; i++)
        if (!spawned[i].handle || !coop_actor(spawned[i].handle)) at = &spawned[i];
    if (at) *at = (Spawned){coop_u32(actor, ACTOR_HANDLE), bank, ordinal, data, pending_scale, 0};
}

// The placement's set-up of a body it spawned: a body without an object is noted; on the owner's game in a session, an
// enemy with an object is one of its shared ones.
void rt_coop_enemy_placed(Cpu *c) {
    if (!atomic_load_explicit(&noting, memory_order_acquire) || c->x[30] != COOP_MAIN(0x384bcc)) return;
    if (!coop_u64(c->x[0], ACTOR_HOLDER)) {
        note_spawned(c->x[0], (uint32_t)c->x[1], (uint32_t)c->x[2], (uint32_t)c->x[3]);
        return;
    }
    if (!here() || !owner()) return;
    uint32_t handle = coop_u32(c->x[0], ACTOR_HANDLE);
    for (unsigned i = 0; i < owned_count; i++)
        if (owned[i] == handle) return;
    if (owned_count < COOP_ENEMIES_OWNED) owned[owned_count++] = handle;
    else if (lines++ < 32)
        rt_log("coop: more than %u enemies of this game's are shared: one is not updated", owned_count);
}

// ---- the owner: its enemies' objects
static int objects_ours(void) {
    uint64_t interface = coop_u64(controller, CONTROLLER_INTERFACE);
    return interface && !coop_u8(controller, CONTROLLER_OWN_PASS) && !coop_u8(interface, INTERFACE_EVENTS);
}
// The object an enemy's body holds, with an owner's reference of ours for as long as it is used; {0, 0} for none.
static CoopPair object_of(Cpu *c, uint64_t actor) {
    uint64_t object = coop_u64(actor, ACTOR_HOLDER), control = coop_u64(actor, ACTOR_HOLDER + 8);
    if (coop_u64(object, 0) != ENEMY_VTABLE || object != control + 0x20 || !coop_shared_lock(c, control))
        return (CoopPair){0, 0};
    return (CoopPair){object, control};
}
// The object's own update, which a mission's controller runs: it sends what changed. Like a player's, it posts an
// event for a state other than the one it posted last, which only a mission's controller takes; that word is written
// here, so no event is posted.
static void owned_update(Cpu *c) {
    for (unsigned i = 0; i < owned_count;) {
        uint64_t actor = coop_actor(owned[i]);
        CoopPair o = actor ? object_of(c, actor) : (CoopPair){0, 0};
        if (!o.object || coop_u8(o.object, OBJECT_OWN) != 1) {
            if (o.object) coop_shared_release(c, &o);
            owned[i] = owned[--owned_count];
            continue;
        }
        uint32_t posted = coop_u32(o.object, OBJECT_STATE) & 0xffff;
        memcpy((void *)(uintptr_t)(o.object + OBJECT_POSTED), &posted, sizeof posted);
        coop_call(c, COOP_MAIN(0x43af2c), o.object, 0, 0, 0, 0);
        coop_shared_release(c, &o);
        i++;
    }
}

static void owned_add(uint32_t handle) {
    for (unsigned i = 0; i < owned_count; i++)
        if (owned[i] == handle) return;
    if (owned_count < COOP_ENEMIES_OWNED) owned[owned_count++] = handle;
}

// The object of a body that stood before the session, with the network spawn's own call (main+0x384c60 at
// main+0x384e18): the interface, the map, the placement, the enemy, its place, its turn and its scale in registers, its
// level and the body's generation on the stack, the object as a weak reference in x8's pair.
static CoopPair member_make(Cpu *c, uint64_t actor, const Spawned *e, uint32_t level) {
    uint64_t interface = coop_u64(controller, CONTROLLER_INTERFACE);
    float sine = 0, cosine = 1;
    if (!coop_read(actor + ACTOR_PLACE, scratch->place, 12) || !coop_read(actor + ACTOR_SINE, &sine, 4) ||
        !coop_read(actor + ACTOR_COSINE, &cosine, 4))
        return (CoopPair){0, 0};
    memset(scratch->turn, 0, sizeof scratch->turn);
    scratch->turn[1] = atan2f(sine, cosine);
    scratch->out = (CoopPair){0, 0};
    Cpu saved = *c;
    uint64_t fpcr = rt_get_fpcr(), fpsr = rt_get_fpsr();
    uint64_t sp = (c->sp - 0x200) & ~15ull, token = e->handle & 0x7ffff, level64 = level;
    memcpy((void *)(uintptr_t)sp, &level64, 8), memcpy((void *)(uintptr_t)(sp + 8), &token, 8);
    c->sp = sp, c->x[8] = coop_address(&scratch->out);
    rt_call(c, COOP_MAIN(0x443de8), 8, interface, (uint64_t)coop_u32(COOP_MAIN(0x1f97dbc), 0), (uint64_t)e->bank,
            (uint64_t)e->ordinal, (uint64_t)e->data, coop_address(scratch->place), coop_address(scratch->turn),
            (uint64_t)e->scale);
    *c = saved;
    rt_set_fpcr(fpcr), rt_set_fpsr(fpsr), rt_fpcr_sync(c);
    CoopPair made = scratch->out;
    scratch->out = (CoopPair){0, 0};
    return made;
}
// The network part that the network spawn gives its body (main+0xfd4b4), and its start, which a body that is already
// in the world has had (coop_players.c, network_part).
static int network_part(Cpu *c, uint64_t actor) {
    uint64_t heap = coop_address(scratch->heap);
    coop_call(c, COOP_MAIN(0x352374), 0, 0, 0, 0, heap);
    uint64_t part = coop_call(c, COOP_MAIN(0x13e17f0), 0x70, heap, 0, 0, 0);
    if (!coop_pointer(part)) return 0;
    scratch->handle = coop_u32(actor, ACTOR_HANDLE);
    coop_call(c, COOP_MAIN(0x1fe93c), part, coop_address(&scratch->handle), 0, 0, 0);
    coop_call(c, COOP_MAIN(0x1ed56c), actor, 0, part, 0, 0);
    coop_call(c, COOP_MAIN(0x1feadc), part, 0, 0, 0, 0);
    return coop_u64(actor, ACTOR_NETWORK) == part;
}
// A body that can have an object: an enemy of this game's, standing, alive, still the one the placement spawned.
static uint32_t promotable(uint64_t actor, const Spawned *e) {
    uint64_t battle = coop_u64(actor, ACTOR_BATTLE);
    uint16_t data = 0, level = 0;
    int32_t hp = (int32_t)coop_u32(battle, BATTLE_HP);
    if (coop_u8(actor, ACTOR_TYPE) != TYPE_ENEMY || coop_u64(actor, ACTOR_HOLDER) ||
        coop_u64(actor, ACTOR_HOLDER + 8) || coop_u64(actor, ACTOR_NETWORK) ||
        (coop_u32(actor, ACTOR_FLAGS) & FLAG_REMOTE) || (coop_u8(actor, ACTOR_CLEANUP) & 6) || hp <= 0 ||
        !coop_read(actor + ACTOR_DATA, &data, 2) || data != e->data ||
        !coop_read(battle + BATTLE_LEVEL, &level, 2) || !level || !e->scale)
        return 0;
    return level;
}
// One body that stood before the session gets its object: the one nearest this game's player.
static void promote(Cpu *c, uint64_t player) {
    float at[3], p[3];
    if (coop_u8(controller, CONTROLLER_MEMBERS) != 1 || !coop_read(player + ACTOR_PLACE, at, sizeof at)) return;
    Spawned *best = NULL;
    uint64_t best_actor = 0;
    float best_d = INFINITY;
    for (unsigned i = 0; i < COOP_ENEMIES_SPAWNED; i++) {
        Spawned *e = &spawned[i];
        uint64_t actor = e->handle && !e->tried ? coop_actor(e->handle) : 0;
        if (!actor || !coop_read(actor + ACTOR_PLACE, p, sizeof p)) continue;
        float d = (p[0] - at[0]) * (p[0] - at[0]) + (p[2] - at[2]) * (p[2] - at[2]);
        if (d < best_d) best = e, best_actor = actor, best_d = d;
    }
    if (!best) return;
    best->tried = 1;
    uint32_t level = promotable(best_actor, best);
    if (!level) return;
    CoopPair made = member_make(c, best_actor, best, level);
    uint16_t data = 0;
    if (coop_u64(made.object, 0) != ENEMY_VTABLE || made.object != made.control + 0x20 ||
        coop_u32(made.object, OBJECT_TOKEN) != (best->handle & 0x7ffff) || coop_u8(made.object, OBJECT_OWN) != 1 ||
        !coop_read(made.object + OBJECT_DATA, &data, 2) || data != best->data) {
        if (made.control) coop_shared_unwatch(c, &made);
        if (lines++ < 32) rt_log("coop: an enemy of this game's (%u) got no object", best->data);
        return;
    }
    // the body holds the weak reference the call gave, as the network spawn's body does
    memcpy((void *)(uintptr_t)(best_actor + ACTOR_HOLDER), &made, sizeof made);
    if (!network_part(c, best_actor)) {
        memset((void *)(uintptr_t)(best_actor + ACTOR_HOLDER), 0, sizeof made);
        coop_shared_unwatch(c, &made);
        coop_call(c, COOP_MAIN(0xbae8b0), made.object, 0, 0, 0, 0);
        return;
    }
    owned_add(best->handle);
    if (promoted++ < 8 || !(promoted & 31))
        rt_log("coop: an enemy of this game's (%u) that stood before the session is shared; %u so far", best->data,
               promoted);
}

// ---- a joined game: the copies
// The step after the game read an enemy's object: one of the owner's that this game has not seen is noted.
void rt_coop_enemy_read(Cpu *c) {
    uint64_t object = c->x[0];
    if (!here() || owner() || c->x[30] != COOP_MAIN(0x3b00d8) || coop_u64(object, 0) != ENEMY_VTABLE ||
        coop_u8(object, OBJECT_OWN) || coop_u64(object, OBJECT_STATION) != owner_station)
        return;
    uint64_t id = coop_u64(object, OBJECT_ID);
    Copy *free = NULL;
    for (unsigned i = 0; i < COOP_ENEMIES_COPIES; i++) {
        if (copies[i].id == id) return;
        if (!free && !copies[i].id) free = &copies[i];
    }
    if (free) *free = (Copy){.id = id};
    else if (lines++ < 32)
        rt_log("coop: more than %u of the owner's enemies at once: one is not shown", COOP_ENEMIES_COPIES);
}

static uint64_t remote_list(void) { return coop_u64(coop_u64(COOP_MAIN(0x1dfc490), 0), 0x88); }
// The object of that id as the game finds it, with the lookup's reference; {0, 0}: the game has none.
static CoopPair lookup(Cpu *c, uint64_t id) {
    scratch->out = (CoopPair){0, 0};
    coop_call(c, COOP_MAIN(0x45a3e0), coop_u64(coop_u64(COOP_MAIN(0x1d55f48), 0), 0), id, 0, 0,
              coop_address(&scratch->out));
    CoopPair found = scratch->out;
    scratch->out = (CoopPair){0, 0};
    return found;
}
// The object holds the enemy as the owner has it (its keys and its HP have arrived), and the owner has not removed it.
static int standing(uint64_t object) {
    int32_t hp = (int32_t)coop_u32(object, OBJECT_HP);
    uint64_t record = coop_u64(object, OBJECT_RECORD);
    return coop_u64(object, OBJECT_KEYS) == 1 && coop_u8(object, OBJECT_HAS_HP) == 1 && hp > 0 && record &&
           !(coop_u32(record, RECORD_FLAGS) & RECORD_REMOVED);
}
// Builds the copy with the game's own builder; 1 when built.
static int build(Cpu *c, Copy *e, uint64_t object, uint32_t world) {
    uint64_t list = remote_list();
    if (!list || (int32_t)coop_u32(list, LIST_FREE) <= 0) return 0;
    uint32_t token = coop_u32(object, OBJECT_TOKEN), scale = coop_u32(object, OBJECT_SCALE);
    uint16_t data = 0, level = coop_u8(object, OBJECT_LEVEL);
    if (!coop_read(object + OBJECT_DATA, &data, sizeof data) || !data || !scale || scale > UINT16_MAX || !level)
        return 0;
    uint16_t scale16 = (uint16_t)scale;
    uint8_t *d = scratch->descriptor;
    memset(d, 0, sizeof scratch->descriptor);
    memcpy(d, &e->id, 8), memcpy(d + 8, &token, 4);     // +0x10 0: entered in the list of remote enemies
    memcpy(d + 0x1a, &data, 2), memcpy(d + 0x20, &scale16, 2), memcpy(d + 0x22, &level, 2);
    if (coop_call(c, COOP_MAIN(0x124360), coop_address(d), 0, 0, 0, 0) & 0xff) return 0;
    uint32_t handle = coop_u32(list + LIST_NODES + 8ull * coop_u8(list, LIST_TAIL), 0);
    uint64_t actor = coop_actor(handle);
    if (!actor || coop_u64(actor, ACTOR_HOLDER) != object) return 0;
    e->handle = handle, e->world = world;
    if (built++ < 8 || !(built & 63))
        rt_log("coop: the owner's enemy %u (level %u) is shown here; %u built", data, level, built);
    return 1;
}
// The enemies this game's own placements made before it joined: the owner's copies stand in their place now. They go
// with the game's own retirement request, once; the placements make no new ones while the session is up.
static void own_retire(Cpu *c) {
    unsigned n = 0;
    for (unsigned i = 0; i < COOP_ENEMIES_SPAWNED; i++) {
        uint64_t actor = spawned[i].handle ? coop_actor(spawned[i].handle) : 0;
        spawned[i].tried = 1;
        if (!actor || coop_u8(actor, ACTOR_TYPE) != TYPE_ENEMY || coop_u64(actor, ACTOR_HOLDER) ||
            (coop_u8(actor, ACTOR_CLEANUP) & 6))
            continue;
        coop_call(c, COOP_MAIN(0x1ef7e0), actor, 0, 0, 0, 0);
        n++;
    }
    if (n) rt_log("coop: %u enemies of this game's own placements give way to the owner's", n);
}
static void copies_update(Cpu *c, uint64_t actor) {
    if (!retired) {
        own_retire(c);
        retired = 1;
    }
    uint32_t world = coop_u32(actor, ACTOR_HANDLE);
    unsigned builds = 0;
    for (unsigned i = 0; i < COOP_ENEMIES_COPIES && builds < COOP_ENEMIES_BUILDS; i++) {
        Copy *e = &copies[i];
        if (!e->id) continue;
        if (e->handle && coop_actor(e->handle)) continue;
        // a copy that went with this game's world (a reset, a travel) is built again; one that went otherwise is not
        if (e->handle && e->world == world) continue;
        CoopPair o = lookup(c, e->id);
        if (!o.object && !o.control) {          // the owner removed it
            *e = (Copy){0};
            continue;
        }
        int done = coop_u64(o.object, 0) == ENEMY_VTABLE && coop_u64(o.object, OBJECT_ID) == e->id &&
                   standing(o.object) && build(c, e, o.object, world);
        coop_shared_unwatch(c, &o);
        builds += done;
    }
}

void coop_enemies_update(Cpu *c, uint64_t actor) {
    if (!here() || !actor) return;
    if (owner()) {
        if (!objects_ours()) return;
        promote(c, actor);
        owned_update(c);
    } else {
        copies_update(c, actor);
    }
}

// ---- the end
int coop_enemies_end(Cpu *c, int attached) {
    if (!atomic_load_explicit(&on, memory_order_acquire)) return 1;
    unsigned n = 0;
    if (owner()) {
        // Each enemy keeps its body as a local one: its object is let go, as a player's is (coop_players.c, untie).
        for (unsigned i = 0; i < owned_count; i++) {
            uint64_t actor = coop_actor(owned[i]);
            CoopPair o = actor ? object_of(c, actor) : (CoopPair){0, 0};
            if (!o.object) continue;
            if (attached) {
                coop_call(c, COOP_MAIN(0x43b0f0), o.object, 0, 0, 0, 0);
                coop_call(c, COOP_MAIN(0xbae8b0), o.object, 0, 0, 0, 0);
            }
            coop_call(c, COOP_MAIN(0x1ed5c4), actor, 0, 0, 0, 0);       // the game's own removal of the part
            CoopPair weak = {coop_u64(actor, ACTOR_HOLDER), coop_u64(actor, ACTOR_HOLDER + 8)};
            if (weak.object == o.object) {
                memset((void *)(uintptr_t)(actor + ACTOR_HOLDER), 0, sizeof weak);
                coop_shared_unwatch(c, &weak);
            }
            coop_shared_release(c, &o);
            n++;
        }
    } else {
        // The copies stand for enemies of a world this game no longer shares: the game's own retirement.
        for (unsigned i = 0; i < COOP_ENEMIES_COPIES; i++) {
            uint64_t actor = copies[i].handle ? coop_actor(copies[i].handle) : 0;
            if (actor && coop_u8(actor, ACTOR_TYPE) == TYPE_ENEMY) {
                coop_call(c, COOP_MAIN(0x1ef7e0), actor, 0, 0, 0, 0);
                n++;
            }
        }
    }
    if (n) rt_log("coop: the session's end: %u %s", n, owner() ? "enemies of this game's keep their bodies"
                                                                : "copies of the owner's enemies retired");
    atomic_store_explicit(&on, 0, memory_order_release);
    return 1;
}
