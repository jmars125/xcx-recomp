// The neutral squad AI hooks: see runtime/squad_ai.h. This file owns no behavior: it finds who the AI object belongs to, keeps the registers around the
// followers, and offers the game reads and calls the followers need.
#include "squad_ai.h"
#include "cpu.h"
#include "host.h"
#include "platform/platform.h"
#include <stdatomic.h>
#include <string.h>

#ifndef MAIN   // (tests/squad_exec_test.py has a made-up one)
#define MAIN 0x7000000000ull
#endif
enum {
    HANDLES_GOT = 0x1d55130, RECORDS = 0x1f90530 /* the party's, as coop_players.c has them */, PARTY_GOT = 0x1d55110, IS_CLASS = 0x2007b0, ART_OF_SLOT = 0x191238, QUEUE = 0x4dfc0,
    OVERDRIVE_TABLE = 0x1dfc988, OVERDRIVE_READY = 0x898e4, SET_TARGET = 0x1ef3fc, SCRIPT_RETURN = 0x13e5ba0,
    TABLE_LIST = 0x1d55a10, TABLE_SLOTS = 0x4c50,
};

static const SquadFollower *followers[SQUAD_FOLLOWERS];
static atomic_int nfollowers;
static atomic_uint on_mask;

int squad_ai_follow(const SquadFollower *f) {
    int n = atomic_load(&nfollowers);
    if (!f || n == SQUAD_FOLLOWERS) return -1;
    followers[n] = f;
    atomic_store(&nfollowers, n + 1);
    return n;
}

void squad_ai_active(int id, int on) {
    if (id < 0 || id >= SQUAD_FOLLOWERS) return;
    if (on) atomic_fetch_or(&on_mask, 1u << id);
    else atomic_fetch_and(&on_mask, ~(1u << id));
}
static uint32_t hooks_on(void) { return atomic_load_explicit(&on_mask, memory_order_relaxed); }

// ---- Reads. The hooks run on the game thread with the game's objects in place; the actor table's entries are checked
// against the handle as the game checks them.
static uint64_t rd64(uint64_t a) { return a ? *(volatile uint64_t *)(uintptr_t)a : 0; }
static uint32_t rd32(uint64_t a) { return a ? *(volatile uint32_t *)(uintptr_t)a : 0; }
static uint16_t rd16(uint64_t a) { return a ? *(volatile uint16_t *)(uintptr_t)a : 0; }
static uint8_t rd8(uint64_t a) { return a ? *(volatile uint8_t *)(uintptr_t)a : 0; }
static uint64_t vfn(uint64_t obj, int off) { return rd64(rd64(obj) + off); }

uint64_t squad_ai_actor(uint32_t h) {
    uint64_t t = rd64(MAIN + HANDLES_GOT);
    if (!t || !(h & 0x7ffffu)) return 0;
    uint64_t e = h & 0x80000000u ? t + 0x1a028 + (uint64_t)((h >> 19) & 0xfff) * 0x18 : t + (uint64_t)(h >> 19) * 0x18;
    return rd32(e + 0x20) == (h & 0x7ffffu) ? rd64(e + 0x10) : 0;
}

// The party object's +0x16 says whether the player is on foot (then +0xc is the one they control, else +0x10).
uint64_t squad_ai_controlled(void) {
    uint64_t party = rd64(MAIN + PARTY_GOT);
    return party ? squad_ai_actor(rd32(party + (rd8(party + 0x16) ? 0xc : 0x10))) : 0;
}

int squad_ai_fighting(uint64_t actor) { return actor && ((rd16(actor + 0xb6) >> 5) & 1); }

// The record of the place a member on foot has, 0 without one; mode: bit 5 for who came with another player.
static uint64_t record_of(uint64_t actor, uint8_t *mode) {
    enum { MODE = 0x3a, MODE_SIZE = 0xb0, FIRST = 0x510, SIZE = 0x748 };
    const uint64_t all = actor && rd8(actor + 0xb4) == SQUAD_ON_FOOT ? rd64(MAIN + RECORDS) : 0, pos = all ? rd16(actor + 0x28e) : SQUAD_MATES;
    return pos < SQUAD_MATES ? *mode = rd8(all + MODE + pos * MODE_SIZE), all + FIRST + pos * SIZE : 0;
}

uint64_t squad_ai_hired(uint64_t actor) {
    enum { KIND = 0x78, KIND_HIRED = 3 };
    uint8_t mode = 0;
    const uint64_t r = record_of(actor, &mode);
    return r && !(mode & 0x20) && rd8(r + KIND) == KIND_HIRED ? r : 0;
}

uint16_t squad_ai_row(uint64_t actor) {
    uint8_t mode = 0;
    if (record_of(actor, &mode) && mode & 0x20) return SQUAD_OTHER;
    const uint64_t r = squad_ai_hired(actor);
    return r ? (uint16_t)(SQUAD_HIRED + rd8(r + 0x79)) : rd16(actor + 0x28c);   // (+0x79: which of the hired)
}

// 1 for a party member's AI (on foot or a Skell), 0 otherwise.
static int member_of(uint64_t ai, SquadMember *out) {
    uint64_t actor = ai ? squad_ai_actor(rd32(ai + 8)) : 0;
    uint8_t kind = actor ? rd8(actor + 0xb4) : 0;
    if (kind != SQUAD_ON_FOOT && kind != SQUAD_SKELL) return 0;
    uint16_t pos = rd16(actor + 0x28e);
    if (pos > 7) return 0;
    out->ai = ai, out->actor = actor, out->row = squad_ai_row(actor), out->pos = (uint8_t)pos, out->kind = kind;
    out->fighting = (uint8_t)squad_ai_fighting(actor);
    out->controlled = actor == squad_ai_controlled();
    return 1;
}

// ---- Game calls (the hooks keep the registers around the followers)
static int is_class(Cpu *c, uint64_t obj, uint64_t cls) { return obj && (rt_call(c, MAIN + IS_CLASS, 2, obj, cls) & 1); }

void squad_ai_palette(Cpu *c, uint64_t actor, int art[SQUAD_SLOTS], uint32_t objections[SQUAD_SLOTS]) {
    const uint64_t holder = actor ? rd64(actor + 0x1e0) : 0;
    const int there = is_class(c, holder, 0xf);
    for (int i = 0; i < SQUAD_SLOTS; i++) {
        const int a = there ? (int)(int32_t)(uint32_t)rt_call(c, MAIN + ART_OF_SLOT, 2, holder, (uint64_t)i) : 0;
        art[i] = a > 0 ? a : 0;
        objections[i] = a > 0 ? (uint32_t)rt_call(c, vfn(holder, 0x90), 4, holder, (uint64_t)i, (uint64_t)0, (uint64_t)0) : SQUAD_NO_SLOT;
    }
}

int squad_ai_down(Cpu *c, uint64_t actor) {
    const uint64_t part = actor ? rd64(actor + 0x200) : 0;
    const int down = is_class(c, part, 0x26) && (uint32_t)rt_call(c, vfn(part, 0x298), 1, part) != 0;
    return down;
}

int squad_ai_stands(Cpu *c, uint32_t handle) {
    const uint64_t foe = squad_ai_actor(handle);
    return foe && rd8(foe + 0xb4) == 5 && squad_ai_fighting(foe) && !squad_ai_down(c, foe);
}

// The engine's target switch main+0x1ef3fc (x1 = a pointer to the handle), in which the scripts' own picks end.
int squad_ai_set_target(Cpu *c, uint64_t actor, uint32_t handle) {
    static uint32_t *buf;
    if (!actor || !squad_ai_stands(c, handle)) return 0;
    if (!buf) buf = mem_kernel_alloc(16, 16);
    if (!buf) return 0;
    *buf = handle;
    rt_call(c, MAIN + SET_TARGET, 2, actor, (uint64_t)(uintptr_t)buf);
    return rd32(actor + 0x138) == handle;
}

// The game's IsReadyGear (main+0x3d93e0): a member on foot asks the Overdrive table about its party position; bit 0: it can start.
int squad_ai_overdrive_ready(Cpu *c, uint64_t actor) {
    const uint64_t table = rd64(MAIN + OVERDRIVE_TABLE);
    if (!actor || !table || rd8(actor + 0xb4) != SQUAD_ON_FOOT) return 0;
    const int ready = (int)(rt_call(c, MAIN + OVERDRIVE_READY, 2, table, (uint64_t)rd16(actor + 0x28e)) & 1);
    return ready;
}

void squad_ai_queue(Cpu *c, uint64_t ai, int act, uint32_t a2, uint32_t a3, uint32_t a4) {
    rt_call(c, MAIN + QUEUE, 5, ai, (uint64_t)(uint32_t)act, (uint64_t)a2, (uint64_t)a3, (uint64_t)a4);
}

// GetRecastState's record (main+0x3d58c0): the arts object (holder +0x12b8) keeps 32 records of 0x130 bytes, keyed by
// art id at +0x38, the state at +0x4c (1 charged, 0 recharging).
int squad_ai_recast(uint64_t actor, int art) {
    uint64_t holder = actor ? rd64(actor + 0x1e0) : 0, arts = holder ? rd64(holder + 0x12b8) : 0;
    if (!arts || art <= 0) return -1;
    for (int i = 0; i < 32; i++)
        if ((int)rd32(arts + 0x38 + (uint64_t)i * 0x130) == art) return (int)rd32(arts + 0x4c + (uint64_t)i * 0x130);
    return -1;
}

// ---- What an art is: BTL_ArtsList's SoulCode (its kind: 1 melee, 2 ranged, 3 debuff, 5 buff, 6 aura, no art has 4; what a
// Soul Voice cue asks for), Buff (the status it puts on: 1 stagger, 3 topple, ...) and column 226ea079 (the TP it costs:
// 1000 for the TP arts, auras and finishers). Read once from the table as the game holds it (its table list keeps each
// table in the file's own layout, as sim_tables.c reads it). A TP art queued below its cost is taken
// by the game and thrown away unused.
enum { ARTS_TABLE = 0xED8A5CFCu, COL_SOUL = 0xFF8C8E73u, COL_BUFF = 0x853465F4u, COL_TP = 0x226EA079u, COL_ATR = 0x1221C4EDu /* the element, 8 the weapon's own */, MAX_ART = 2048 };
static uint16_t art_tp[MAX_ART], art_buff[MAX_ART];
static uint8_t art_soul[MAX_ART], art_atr[MAX_ART];
static atomic_int facts_state;   // 0 not read, 1 read, 2 reading

static int type_size(uint8_t t) {
    static const uint8_t size[14] = {0, 1, 2, 4, 1, 2, 4, 4, 4, 4, 1, 4, 1, 2};
    return t < 14 ? size[t] : -1;
}

static uint32_t cell_at(uint64_t at, int size) { return size == 1 ? rd8(at) : size == 2 ? rd16(at) : rd32(at); }

// A table the game holds, by its name hash: its address, 0 when it isn't there (yet).
static uint64_t find_table(uint32_t hash) {
    const unsigned i = sim_table_number(hash);
    return i == ~0u ? 0 : rd64(rd64(rd64(MAIN + TABLE_LIST)) + TABLE_SLOTS + 8ull * i);
}

// Up to 4 columns of table t by name hash into col/size (-1 where missing); 0 when the column list can't be read.
static int find_columns(uint64_t t, const uint32_t *want, int n, int *col, int *size) {
    uint32_t cc = rd32(t + 8), co = rd32(t + 24), so = rd32(t + 40), off = 0;
    for (int k = 0; k < n; k++) col[k] = -1, size[k] = 0;
    for (uint32_t i = 0; i < cc && i < 1024; i++) {
        uint64_t d = t + co + 3ull * i;
        uint16_t name = (uint16_t)(rd8(d + 1) | rd8(d + 2) << 8);
        int sz = type_size(rd8(d));
        if (sz < 0) return 0;
        for (int k = 0; k < n; k++)
            if (rd32(t + so + name) == want[k] && sz > 0 && sz <= 4) col[k] = (int)off, size[k] = sz;
        off += (uint32_t)sz;
    }
    return 1;
}

// One cell of row id (the table's own row ids, from its base); 0 outside the table or for a missing column.
static uint32_t cell_of(uint64_t t, uint32_t id, int col, int size) {
    uint32_t rows = rd32(t + 12), base = rd32(t + 16), ro = rd32(t + 32), rl = rd32(t + 36);
    if (col < 0 || id < base || id - base >= rows) return 0;
    return cell_at(t + ro + (uint64_t)(id - base) * rl + (uint32_t)col, size);
}

// ---- The weapons a character wears, by type (BTL_ArtsList WpnType: ranged 1 assault rifle, 2 sniper rifle, 3 dual
// guns, 4 gatling gun, 5 ray gun, 6 psycho launchers, 13 multigun; melee 7 longsword, 8 javelin, 9 dual swords, 10
// shield, 11 knife, 12 photon saber). A worn weapon's WPN_PcList row gives its type; a slot that can't be read counts
// as the class's own weapon (the class table's near and far columns).
enum { WPN_TABLE = 0x6820913Cu, COL_WPNTYPE = 0x56553282u, CLASS_TABLE = 0x7CFF813Bu, COL_NEAR = 0x66CA49D3u,
       COL_FAR = 0x8D8631DDu };

// Read from the tables as they are now, once a fight. The class table only when a weapon can't be read.
void squad_ai_weapon_types(const int wpn_row[2], int cls, int out[2]) {
    static const uint32_t type[1] = {COL_WPNTYPE}, own[2] = {COL_FAR, COL_NEAR};
    int col[2], size[2];
    uint64_t t = find_table(WPN_TABLE);
    const int there = t && find_columns(t, type, 1, col, size);
    for (int k = 0; k < 2; k++) out[k] = there && wpn_row[k] > 0 ? (int)cell_of(t, (uint32_t)wpn_row[k], col[0], size[0]) : 0;
    if ((out[0] && out[1]) || cls <= 0 || !(t = find_table(CLASS_TABLE)) || !find_columns(t, own, 2, col, size)) return;
    for (int k = 0; k < 2; k++)
        if (!out[k]) out[k] = (int)cell_of(t, (uint32_t)cls, col[k], size[k]);
}

static int read_art_facts(void) {   // 0: the table isn't there yet
    uint64_t t = find_table(ARTS_TABLE);
    static const uint32_t want[4] = {COL_SOUL, COL_BUFF, COL_TP, COL_ATR};
    int col[4], size[4], got = 0;
    if (t && find_columns(t, want, 4, col, size))
        for (uint32_t id = 0; id < MAX_ART; id++) {
            art_soul[id] = (uint8_t)cell_of(t, id, col[0], size[0]);
            art_buff[id] = (uint16_t)cell_of(t, id, col[1], size[1]);
            art_tp[id] = (uint16_t)cell_of(t, id, col[2], size[2]);
            art_atr[id] = (uint8_t)cell_of(t, id, col[3], size[3]);
            got += art_soul[id] != 0;
        }
    if (t) rt_log("squad ai: art facts for %d arts", got);
    return t != 0;
}

static int facts_ready(void) {
    if (atomic_load_explicit(&facts_state, memory_order_acquire) == 1) return 1;
    int expect = 0;
    if (!rt_world_loaded() || !atomic_compare_exchange_strong(&facts_state, &expect, 2)) return 0;
    const int read = read_art_facts();
    atomic_store_explicit(&facts_state, read, memory_order_release);
    return read;
}

int squad_ai_art_info(int art, SquadArtInfo *out) {
    if (art <= 0 || art >= (int)MAX_ART || !facts_ready()) return 0;
    out->soul = art_soul[art], out->element = art_atr[art], out->buff = art_buff[art], out->tp = art_tp[art];
    return 1;
}

// ---- The hooks
typedef struct { uint64_t x[31]; __uint128_t v[8]; } Regs;
static void save(Cpu *c, Regs *r) { memcpy(r->x, c->x, sizeof r->x), memcpy(r->v, c->v, sizeof r->v); }
static void load(Cpu *c, const Regs *r) { memcpy(c->x, r->x, sizeof r->x), memcpy(c->v, r->v, sizeof r->v); }

// IsEnd entry: x1 = the fighter's AI object.
static void tick_run(Cpu *c, uint32_t on) {
    SquadMember m;
    const SquadMember *mp = member_of(c->x[1], &m) ? &m : NULL;
    Regs r;
    save(c, &r);
    for (int i = 0, n = atomic_load(&nfollowers); i < n; i++)
        if ((on >> i & 1) && followers[i]->tick) {
            followers[i]->tick(c, mp);
            load(c, &r);
        }
}

// The queue's entry: x0 = the AI object, w1 = the act, w2 its first argument.
static int reserve_run(Cpu *c, uint32_t on) {
    SquadMember m;
    const SquadMember *mp = member_of(c->x[0], &m) ? &m : NULL;
    int act = (int)(uint32_t)c->x[1], drop = 0;
    uint32_t arg = (uint32_t)c->x[2];
    Regs r;
    save(c, &r);
    for (int i = 0, n = atomic_load(&nfollowers); i < n && !drop; i++)
        if ((on >> i & 1) && followers[i]->reserve) {
            drop = followers[i]->reserve(c, mp, act, arg);
            load(c, &r);
        }
    return drop;
}

// A native a squad script picks a target with: x0 = the script call's arguments, x1 = the AI object. Skipped, it answers as if it had found
// the target there is: ChoiceTarget (0) hands the script an int 1 through the script-return setter, the other two return 0.
static int retarget_run(Cpu *c, int native, uint32_t on) {
    static uint8_t *one;
    SquadMember m;
    if (!member_of(c->x[1], &m)) return 0;
    Regs r;
    int skip = 0;
    save(c, &r);
    for (int i = 0, n = atomic_load(&nfollowers); i < n && !skip; i++)
        if ((on >> i & 1) && followers[i]->retarget) skip = followers[i]->retarget(c, &m), load(c, &r);
    if (!skip) return 0;
    if (!native) {
        if (!one && !(one = mem_kernel_alloc(16, 16))) return 0;
        memset(one, 0, 8), one[0] = 3 /* an int */, one[4] = 1;
        rt_call(c, MAIN + SCRIPT_RETURN, 2, c->x[0], (uint64_t)(uintptr_t)one);
    }
    c->x[0] = !native;
    return 1;
}

// The target part setter's entry: x0 the actor, w1 the part.
static void part_run(Cpu *c, uint32_t on) {
    for (int i = 0, n = atomic_load(&nfollowers); i < n; i++)
        if ((on >> i & 1) && followers[i]->part) c->x[1] = followers[i]->part(c->x[0], (uint32_t)c->x[1]);
}

void rt_squad_ai_tick(Cpu *c) {
    const uint32_t on = hooks_on();
    if (on) tick_run(c, on);
}

int rt_squad_ai_reserve(Cpu *c) {
    const uint32_t on = hooks_on();
    return on ? reserve_run(c, on) : 0;
}

int rt_squad_ai_retarget(Cpu *c, int native) {
    const uint32_t on = hooks_on();
    return on ? retarget_run(c, native, on) : 0;
}

void rt_squad_ai_part(Cpu *c) {
    const uint32_t on = hooks_on();
    if (on) part_run(c, on);
}
