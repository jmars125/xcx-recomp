// The game's loaded characters, read from memory without calling game code or writing anything (XCX DE 2.0.0).
//
// The actor registry is the static object at [main+0x1d557a8] (main+0x1f5750 collects its handles for the battle AI's
// natives): 32 group pointers from +0x70. A group has its kind mask at +0x84 (one bit, 1 << its index: 0x04 party
// members on foot, 0x10 Skells, 0x20 enemies) and its actor handles in a ring list at +0x20 (a sentinel node; a node's
// next at +0, the handle at +0x10). A handle resolves through the handle table at [main+0x1d55130] as main+0x1a2dc
// does: index = handle >> 19, 0x18 bytes an entry from +0x10 (the object, then the serial, handle & 0x7ffff, at +0x20);
// a handle with bit 31 set takes 12 index bits and the table's second block, 0x1a028 bytes in. An actor's position is
// at +0x50; its current target is the handle at +0x138 (main+0x4e13c, which the AI's target natives use; 0 none); bit
// 5 of the halfword at +0xb6 is set while it is in a fight.
// Where its body is: *(actor+0xa0) is its model part, whose *(+0x1f0) keeps two world points that follow the model: the
// top of the body at +0x30 (a person 1.6 to 1.9 m over the feet, a Skell 7.5 m) and its middle at +0x50 (1.0 and 4.1 m;
// 0.3 to 10 m on the 12 kinds of enemy read on 2026-12-11).
// The party: four slots of 0x14 bytes at [main+0x1d55110] +0xc, the leader's first: the member's actor handle, their
// Skell's at +4 (0 without one; it stays there while they are out of it), and the byte at +0xa is 1 while they are on foot.
#include "battle_actors.h"
#include "host.h"
#include "platform/platform.h"
#include <math.h>
#include <string.h>

extern const char rt_game_name[];

#define MAIN 0x7000000000ull
#define REGISTRY_GOT 0x1d557a8u
#define HANDLES_GOT 0x1d55130u
#define PARTY_GOT 0x1d55110u
#define GROUPS 32
#define PER_GROUP 512   // a group's ring is walked this far at most (a torn list mid-change cannot loop)

static int rd(uint64_t a, void *out, uint64_t n) { return a && a < RT_ADDRESS_LIMIT && plat_mem_read(a, out, n); }
static uint64_t rd64(uint64_t a) {
    uint64_t v = 0;
    return rd(a, &v, 8) ? v : 0;
}
static uint32_t rd32(uint64_t a) {
    uint32_t v = 0;
    return rd(a, &v, 4) ? v : 0;
}

int battle_actors_available(void) { return !strcmp(rt_game_name, "2.0.0"); }

static uint64_t handles(void) { return battle_actors_available() ? rd64(MAIN + HANDLES_GOT) : 0; }

// Each read is a system call (about 0.25 us on Windows), so the ones below take whole blocks: an entry's object and
// serial in one read, an actor's position, flags and target in one, a ring node's next and handle in one.
static uint64_t resolve(uint64_t table, uint32_t h) {
    if (!table || !(h & 0x7ffffu)) return 0;
    uint64_t e = h & 0x80000000u ? table + 0x1a028 + (uint64_t)((h >> 19) & 0xfff) * 0x18
                                 : table + (uint64_t)(h >> 19) * 0x18;
    struct { uint64_t obj; uint32_t pad[2], serial; } en;   // entry +0x10: the object, +0x20: the serial
    return rd(e + 0x10, &en, 0x14) && en.serial == (h & 0x7ffffu) ? en.obj : 0;
}

static int read_actor(uint64_t table, uint32_t h, uint32_t side, BattleActor *a) {
    uint8_t b[0xec];   // the actor's +0x50..+0x13c
    uint64_t act = resolve(table, h);
    if (!act || !rd(act + 0x50, b, sizeof b)) return 0;
    uint16_t fl;
    memcpy(a->pos, b, 12), memcpy(&fl, b + 0x66, 2), memcpy(&a->target, b + 0xe8, 4);
    a->act = act, a->handle = h, a->side = side, a->fighting = (fl >> 5) & 1;
    return isfinite(a->pos[0]) && isfinite(a->pos[1]) && isfinite(a->pos[2]);
}

int battle_actor_pilots(BattlePilot out[BATTLE_PARTY]) {
    uint64_t party = battle_actors_available() ? rd64(MAIN + PARTY_GOT) : 0;
    uint8_t b[BATTLE_PARTY * 0x14];
    int n = 0;
    if (!party || !rd(party + 0xc, b, sizeof b)) return 0;
    for (int i = 0; i < BATTLE_PARTY; i++) {
        uint32_t h[2];   // the member, their Skell
        memcpy(h, b + i * 0x14, sizeof h);
        const int foot = b[i * 0x14 + 0xa] != 0;
        if (h[0] && h[1]) out[n++] = (BattlePilot){h[foot ? 0 : 1], h[foot ? 1 : 0], !foot};
    }
    return n;
}

uint64_t battle_actor_leader(void) {
    uint64_t table = handles(), party = table ? rd64(MAIN + PARTY_GOT) : 0;
    uint8_t foot = 0;
    return party && rd(party + 0x16, &foot, 1) ? resolve(table, rd32(party + (foot ? 0xc : 0x10))) : 0;
}

int battle_actor_fights(uint64_t act) {
    uint16_t fl = 0;
    return act && rd(act + 0xb6, &fl, 2) && ((fl >> 5) & 1);
}

int battle_actor_read(uint32_t handle, uint32_t side, BattleActor *out) {
    return read_actor(handles(), handle, side, out);
}

// A quarter of the way from the middle to the top: a person's chest (1.2 m), a Skell's (5 m). Three reads. A point that
// cannot be read or is nowhere near the feet (a model still loading) gives the height a person or a Skell would have.
void battle_actor_body(const BattleActor *a, float out[3]) {
    const uint64_t model = rd64(a->act + 0xa0), points = model ? rd64(model + 0x1f0) : 0;
    float b[11];   // the top at 0, the middle at 8
    if (points && rd(points + 0x30, b, sizeof b)) {
        float p[3];
        for (int i = 0; i < 3; i++) p[i] = b[8 + i] + 0.25f * (b[i] - b[8 + i]);
        const float dx = p[0] - a->pos[0], dy = p[1] - a->pos[1], dz = p[2] - a->pos[2];
        if (dx * dx + dy * dy + dz * dz < 200.0f * 200.0f) {   // false for a NaN too
            memcpy(out, p, sizeof p);
            return;
        }
    }
    out[0] = a->pos[0], out[1] = a->pos[1] + (a->side == ACTOR_SKELL ? 5.0f : 1.2f), out[2] = a->pos[2];
}

int battle_actors(BattleActor *out, int max, int fighting) {
    static int told;
    uint64_t table = handles(), reg = table ? rd64(MAIN + REGISTRY_GOT) : 0, grps[GROUPS];
    if (!reg || !rd(reg + 0x70, grps, sizeof grps)) return 0;
    int n = 0;
    for (int g = 0; g < GROUPS && n < max; g++) {
        uint32_t side = grps[g] ? rd32(grps[g] + 0x84) : 0;
        if (!(side & (ACTOR_PARTY | ACTOR_SKELL | ACTOR_ENEMY))) continue;
        uint64_t head = rd64(grps[g] + 0x20);
        int k = 0;
        struct { uint64_t next, pad; uint32_t handle; } node;   // +0: the next node, +0x10: the handle
        for (uint64_t nd = head ? rd64(head) : 0; nd && nd != head && k < PER_GROUP && n < max; nd = node.next, k++) {
            if (!rd(nd, &node, 0x14)) break;
            if (read_actor(table, node.handle, side, &out[n]) && (out[n].fighting || !fighting)) n++;
        }
        if (k == PER_GROUP && !told)
            told = 1, rt_log("battle actors: a group's list reached %d; any past them are left out", PER_GROUP);
    }
    return n;
}

int battle_actors_refresh(const BattleActor *list, int n, BattleActor *out) {
    uint64_t table = handles();
    int kept = 0;
    for (int i = 0; i < n; i++)
        if (read_actor(table, list[i].handle, list[i].side, &out[kept]) && out[kept].fighting) kept++;
    return kept;
}
