// What a chooser sees (squad_choice.h), filled once per question from the game's own objects. A question needs several hundred fields,
// so they are plain loads: the caller is inside the game's own battle step, on the game thread, with these objects in use.
#include "squad_exec.h"
#include "battle_actors.h"
#include "cpu.h"
#include "host.h"
#include "squad_position.h"
#include <math.h>
#include <string.h>

#ifndef MAIN   // (tests put the game's memory elsewhere)
#define MAIN 0x7000000000ull
#endif
_Static_assert(SLOT_BACK == SQUAD_SIDE_BACK && SLOT_SIDE == SQUAD_SIDE_SIDE, "one number for a side");
enum {
    REGISTRY_GOT = 0x1d557a8, BUFF_CACHE = 0x1e02cc8, GEAR = 0x1dfc988, SOUL = 0x1e0b150, GAMEDATA = 0x1dc1408, IS_CLASS = 0x2007b0,
    ENEMY_PARAMS = 0x1da830, PART_HP = 0x1c5320, PART_HP_MAX = 0x1c5af4, TABLE_OF = 0x3dd6e0, TABLE_BITS = 0x3ddf54,
    STR_FLAG = 0x179fd53, STR_NAMED = 0x17a400e, EN_LIST_HASH = 0x674672b0,
    GROUPS = 32, PER_GROUP = 512 /* as battle_actors.c walks */, GROUP_PARTY = 0x04, GROUP_SKELL = 0x10, GROUP_ENEMY = 0x20,
    BUFF_ROWS = 400, BUFF_SLOTS = 63, BUFF_SIZE = 0x88, AURA_SLOT = 37, KIND_DEBUFF_ROW = 1, ROW_DECOY = 46, ROW_INVINCIBILITY = 51, ROW_INVINCIBLE = 256,
    PC_TABLE = 0xf8, PC_SIZE = 0x7f8, PCS = 23, E_CLASS = 0x2f0, E_WEAPONS = 0x80, WEAPON_REC = 0x34, FIGHTERS = 96,
};

static uint64_t rd64(uint64_t a) { return a ? *(volatile uint64_t *)(uintptr_t)a : 0; }
static uint32_t rd32(uint64_t a) { return a ? *(volatile uint32_t *)(uintptr_t)a : 0; }
static uint16_t rd16(uint64_t a) { return a ? *(volatile uint16_t *)(uintptr_t)a : 0; }
static uint8_t rd8(uint64_t a) { return a ? *(volatile uint8_t *)(uintptr_t)a : 0; }
static float rdf(uint64_t a) { return a ? *(volatile float *)(uintptr_t)a : 0; }
static uint64_t vfn(uint64_t obj, int off) { return rd64(rd64(obj) + (uint64_t)off); }
static int is_class(Cpu *c, uint64_t obj, uint64_t cls) { return obj && (rt_call(c, MAIN + IS_CLASS, 2, obj, cls) & 1); }
static uint8_t byte_of(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

typedef struct { uint64_t actor; uint32_t handle; int side; float d; } Fighter;

// Everyone in the fight from the game's actor registry: the party, their Skells, the foes.
static int fighters(Fighter *out, uint64_t me) {
    const uint64_t reg = rd64(MAIN + REGISTRY_GOT);
    int n = 0;
    for (int g = 0; reg && g < GROUPS; g++) {
        const uint64_t grp = rd64(reg + 0x70 + 8 * (uint64_t)g);
        const uint32_t mask = grp ? rd32(grp + 0x84) : 0;
        const int side = (int)(mask & GROUP_ENEMY ? GROUP_ENEMY : mask & GROUP_SKELL ? GROUP_SKELL : mask & GROUP_PARTY);
        const uint64_t head = side ? rd64(grp + 0x20) : 0;
        int k = 0;
        for (uint64_t nd = rd64(head); nd && nd != head && k < PER_GROUP && n < FIGHTERS; nd = rd64(nd), k++) {
            const uint32_t h = rd32(nd + 0x10);
            const uint64_t a = squad_ai_actor(h);
            if (!a || !squad_ai_fighting(a) || rdf(a + 0x50) != rdf(a + 0x50)) continue;
            out[n++] = (Fighter){a, h, side, side == GROUP_ENEMY ? squad_view_distance(me, a) : 0};
        }
    }
    return n;
}

// The 63 buff slots of a battle part: which statuses, the aura, and the debuffs as the game counts them.
typedef struct { uint32_t status; uint16_t aura; int debuffs, decoy; } Buffs;
static Buffs buffs_of(uint64_t part) {
    Buffs b = {0};
    for (int i = 0; part && i < BUFF_SLOTS; i++) {
        const uint64_t e = part + 0x368 + (uint64_t)i * BUFF_SIZE;
        const uint32_t row = rd32(e + 4);
        if (!row || row > BUFF_ROWS) continue;
        if (row < 32) b.status |= 1u << row;
        if (row == ROW_INVINCIBLE || row == ROW_INVINCIBILITY) b.status |= 1;
        if (i == AURA_SLOT) b.aura = (uint16_t)row;
        if (row == ROW_DECOY) {
            const float hits = rdf(e + 0x30);
            if (hits > 0 && hits < 1000) b.decoy = (int)ceilf(hits);
        }
        const uint64_t r = MAIN + BUFF_CACHE + 0x10 + (uint64_t)(row - 1) * 0x30;
        if (rd32(r) != row || rd8(r + 6) != KIND_DEBUFF_ROW || row == 270 || row == 278) continue;
        b.debuffs += !(row <= 31 && ((0x800009a0u >> row) & 1));   // (knockback, bind, appendage lost, crash, the second stagger)
    }
    return b;
}

static int in_air(Cpu *c, uint64_t actor) {
    const uint64_t mv = rd64(actor + 0x1f8), in = mv ? rd64(mv + 0x20) : 0;
    return in && rd8(in + 0x20) && !(rt_call(c, vfn(in, 0x58), 1, in) & 1);
}

static int soul_cue(int pos) {
    const uint64_t m = rd64(MAIN + SOUL), blk = m ? m + 8 + (uint64_t)pos * 0x410 : 0;
    const uint32_t k = rd32(blk) ? rd32(blk + 8) : 0;
    const uint64_t e = blk + (uint64_t)k * 0x28;
    return k && rd32(e + 0x34) == 3 ? rd16(e + 0x1a) : 0;
}

static int overdrive(uint16_t pos) {
    const uint64_t g = rd64(MAIN + GEAR);
    return g && pos <= 3 && rd32(g + 8 + (uint64_t)pos * 0x30) == 1;
}

// What the tables say of a kind of foe doesn't change: kept by row and level, so a fight asks the game once for each.
typedef struct { uint32_t key; int8_t named; uint8_t known; int16_t resist[SQUAD_ELEMENTS]; } FoeKind;
static const FoeKind *foe_kind(Cpu *c, uint16_t row, int level) {
    static FoeKind kept[32];
    static unsigned next;
    static uint8_t *buf;
    const uint32_t key = (uint32_t)row << 16 | (uint16_t)level;
    for (int i = 0; i < 32; i++)
        if (kept[i].known && kept[i].key == key) return &kept[i];
    FoeKind *k = &kept[next++ % 32];
    memset(k, 0, sizeof *k);
    const uint64_t t = rt_call(c, MAIN + TABLE_OF, 1, (uint64_t)EN_LIST_HASH);
    if (!buf) buf = mem_kernel_alloc(0x200, 16);
    if (!t || !buf) return k;   // (asked again next time)
    k->named = (uint32_t)rt_call(c, MAIN + TABLE_BITS, 4, t, MAIN + STR_FLAG, (uint64_t)row, MAIN + STR_NAMED) != 0;
    memset(buf, 0, 0x200);
    rt_call(c, MAIN + ENEMY_PARAMS, 3, (uint64_t)(uintptr_t)buf, (uint64_t)row, (uint64_t)(uint16_t)level);
    for (int i = 0; i < SQUAD_ELEMENTS; i++) k->resist[i] = (int16_t)(int32_t)rd32((uint64_t)(uintptr_t)buf + 0x40 + 4 * (uint64_t)i);
    k->key = key, k->known = 1;
    return k;
}

// The open appendage with the least HP left, in percent of its own; a Ghost's lit weak spot goes first. -1 none. part: its number, from 1.
static int part_to_break(Cpu *c, uint64_t actor, uint64_t battle, int *part) {
    const uint64_t parts = rd64(actor + 0x208);
    if (!is_class(c, parts, 0x20)) return -1;
    const uint64_t lit = battle ? rd64(battle + 0x3e78) : 0;
    if (lit & 0xff00000000ull) {
        const int hp = (int)(uint32_t)rt_call(c, MAIN + PART_HP, 2, parts, (uint64_t)(uint32_t)lit);
        const int max = (int)(uint32_t)rt_call(c, MAIN + PART_HP_MAX, 2, parts, (uint64_t)(uint32_t)lit);
        if (hp > 0 && max > 0) return *part = (int)(uint32_t)lit, (int)((int64_t)hp * 100 / max);
    }
    const uint64_t base = rd64(parts + 0xd0);
    const int n = (int)rd32(parts + 0xd8);
    int best = -1;
    if (!base || n <= 0 || n > 64) return -1;
    for (int i = 0; i < n && i < 16; i++) {
        const uint64_t e = base + (uint64_t)i * 0x4f0;
        const int hp = (int)rd32(e + 0xc), max = (int)rd32(e + 0x10);
        int open = hp >= 1 && max > 0;
        for (int j = 0; open && j < 2; j++) {   // the parts it hangs under must be gone
            const uint8_t up = rd8(e + 0x24 + (uint64_t)j);
            if (up && up <= n && (int)rd32(base + (uint64_t)(up - 1) * 0x4f0 + 0xc) > 0) open = 0;
        }
        const int pct = open ? (int)((int64_t)hp * 100 / max) : -1;
        if (open && (best < 0 || pct < best)) best = pct, *part = i + 1;
    }
    return best;
}

// The nearest first; the ones a and b, the member's own target and the leader's, always among the first SQUAD_FOES.
static void order_foes(Fighter *foe, int n, uint32_t a, uint32_t b) {
    for (int i = 1; i < n; i++) {
        const Fighter x = foe[i];
        int k = i;
        for (; k > 0 && foe[k - 1].d > x.d; k--) foe[k] = foe[k - 1];
        foe[k] = x;
    }
    for (int i = SQUAD_FOES, last = SQUAD_FOES - 1; i < n; i++) {
        if (foe[i].handle != a && foe[i].handle != b) continue;
        while (foe[last].handle == a || foe[last].handle == b) last--;
        const Fighter x = foe[i];
        foe[i] = foe[last], foe[last--] = x;
    }
}

int squad_view(Cpu *c, const SquadMember *m, const uint8_t weapon[2], SquadFight *f, SquadSelf *s) {
    Fighter all[FIGHTERS], foe[FIGHTERS];
    int nf = 0;
    const int n = fighters(all, m->actor);
    const uint64_t leader = squad_ai_controlled();
    uint64_t mate[SQUAD_MATES] = {0};
    uint32_t target[SQUAD_MATES] = {0};
    BattlePilot pilot[BATTLE_PARTY];   // the one of member and Skell that is not in use keeps its fight flag
    const int pilots = battle_actor_pilots(pilot);
    memset(f, 0, sizeof *f);
    f->leader = f->leader_foe = -1;
    for (int i = 0; i < n; i++) {
        const uint64_t a = all[i].actor;
        if (all[i].side == GROUP_ENEMY) {
            foe[nf++] = all[i];
            continue;
        }
        const uint16_t pos = rd16(a + 0x28e);
        int idle = 0;
        for (int k = 0; k < pilots; k++) idle |= pilot[k].idle == all[i].handle;
        if (idle || pos >= SQUAD_MATES || mate[pos]) continue;
        SquadMate *q = &f->mate[pos];
        mate[pos] = a, target[pos] = rd32(a + 0x138);
        const uint64_t battle = rd64(a + 0x200);
        const Buffs b = buffs_of(battle);
        q->row = squad_ai_row(a), q->target = -1, q->hp = q->tp = q->level = -1;
        int down = 0;
        if (is_class(c, battle, 0x26)) {
            q->hp = (int16_t)(uint32_t)rt_call(c, vfn(battle, 0x288), 1, battle);
            q->tp = (int16_t)(uint32_t)rt_call(c, vfn(battle, 0x158), 2, battle, (uint64_t)2);
            q->level = (int16_t)(uint32_t)rt_call(c, vfn(battle, 0xc0), 1, battle);
            down = (uint32_t)rt_call(c, vfn(battle, 0x298), 1, battle) != 0;
        }
        q->status = b.status, q->aura = b.aura, q->decoy = byte_of(b.decoy), q->debuffs = byte_of(b.debuffs);
        q->cue = byte_of(soul_cue(pos));
        q->flags = (uint8_t)(MATE_HERE | (down ? MATE_DOWN : 0) | (overdrive(pos) ? MATE_OVERDRIVE : 0) | (all[i].side == GROUP_SKELL ? MATE_SKELL : 0) |
                             (a == leader ? MATE_LEADER : 0) | (in_air(c, a) ? MATE_AIR : 0));
        if (a == leader) f->leader = (int8_t)pos;
    }
    if (m->pos >= SQUAD_MATES || mate[m->pos] != m->actor) return 0;
    s->me = m->pos;
    const uint32_t wants = leader ? rd32(leader + 0x138) : 0;
    order_foes(foe, nf, wants, target[m->pos]);
    for (int i = 0; i < nf; i++) {
        const uint64_t a = foe[i].actor, battle = rd64(a + 0x200);
        const int fighter = is_class(c, battle, 0x26), down = fighter && (uint32_t)rt_call(c, vfn(battle, 0x298), 1, battle) != 0;
        f->standing += !down;
        if (i >= SQUAD_FOES) continue;
        SquadFoe *q = &f->foe[f->foes++];
        const Buffs b = buffs_of(battle);
        q->handle = foe[i].handle, q->row = rd16(a + 0x28c), q->hp = q->level = -1;
        if (fighter) {
            q->hp = (int16_t)(uint32_t)rt_call(c, vfn(battle, 0x288), 1, battle);
            q->level = (int16_t)(uint32_t)rt_call(c, vfn(battle, 0xc0), 1, battle);
        }
        q->status = b.status, q->aura = b.aura, q->debuffs = byte_of(b.debuffs), q->part = -1;
        if (rd8(a + 0xb4) == 5 && is_class(c, battle, 0x2a)) {
            const FoeKind *k = foe_kind(c, q->row, q->level);
            memcpy(q->resist, k->resist, sizeof q->resist);
            q->flags |= (uint8_t)((k->known ? FOE_RESISTS : 0) | (k->named ? FOE_NAMED : 0));
            q->part = (int16_t)part_to_break(c, a, battle, &(int){0});
        }
        q->distance = (uint16_t)(foe[i].d < 0 || foe[i].d > 6000 ? 65535 : foe[i].d * 10.0f + 0.5f);
        q->flags |= (uint8_t)((down ? FOE_DOWN : 0) | (in_air(c, a) ? FOE_AIR : 0));
        const uint64_t at = squad_ai_actor(rd32(a + 0x138));
        q->target = at ? -2 : -1;
        for (int k = 0; k < SQUAD_MATES; k++) {
            if (at && mate[k] == at) q->target = (int8_t)k;
            if (mate[k] && target[k] == q->handle) f->mate[k].target = (int8_t)i;
        }
        if (q->handle == wants && !down) f->leader_foe = (int8_t)i;
    }
    int art[SQUAD_SLOTS];
    uint32_t objections[SQUAD_SLOTS];
    squad_ai_palette(c, m->actor, art, objections);
    for (int i = 0; i < SQUAD_SLOTS; i++) {
        SquadArtInfo x = {0};
        s->slot[i] = (SquadSlot){0};
        if (!art[i]) continue;
        squad_ai_art_info(art[i], &x);
        s->slot[i] = (SquadSlot){.art = (uint16_t)art[i], .objections = (uint16_t)objections[i], .buff = x.buff, .tp = x.tp,
                                 .charge = (int8_t)squad_ai_recast(m->actor, art[i]), .soul = x.soul, .element = x.element, .side = (uint8_t)squad_position_side(art[i])};
    }
    s->revive = -1;
    for (int i = SQUAD_MATES - 1; (int)rd32(m->ai + SQUAD_AI_RESCUE) >= 0 && i >= 0; i--)
        if (f->mate[i].flags & MATE_DOWN) s->revive = (int8_t)i;
    s->weapon[0] = weapon[0], s->weapon[1] = weapon[1];
    return 1;
}

int squad_view_part(Cpu *c, uint32_t foe) {
    const uint64_t a = squad_ai_actor(foe), battle = a && rd8(a + 0xb4) == 5 ? rd64(a + 0x200) : 0;
    int part = 0;
    if (is_class(c, battle, 0x2a)) part_to_break(c, a, battle, &part);
    return part;
}

// The save's record of the character, or a hired avatar's own: the worn weapons' types, a class's own where one can't be read.
void squad_view_weapons(const SquadMember *m, uint8_t out[2]) {
    const uint64_t game = rd64(MAIN + GAMEDATA), e = m->row < PCS ? game + PC_TABLE + (uint64_t)m->row * PC_SIZE : squad_ai_hired(m->actor);
    int worn[2], type[2];
    out[0] = out[1] = 0;
    if (!e || !game) return;
    for (int k = 0; k < 2; k++) worn[k] = rd16(e + E_WEAPONS + WEAPON_REC * (uint64_t)k) & 0x1fff;
    squad_ai_weapon_types(worn, (int)rd32(e + E_CLASS), type);
    for (int k = 0; k < 2; k++) out[k] = byte_of(type[k]);
    if (!out[0] || !out[1]) out[0] = out[1] = 0;
}

float squad_view_distance(uint64_t a, uint64_t b) {
    if (!a || !b) return -1;
    const float x = rdf(a + 0x50) - rdf(b + 0x50), y = rdf(a + 0x54) - rdf(b + 0x54), z = rdf(a + 0x58) - rdf(b + 0x58);
    return sqrtf(x * x + y * y + z * z);
}
