// runtime/squad_view.c without the game: which foes a chooser is shown when there are more than fit, and which part of one is nearest to breaking. Built and run by tests/squad_exec_test.py.
#include <stdio.h>
#include <stdint.h>
static uint8_t img[0x1e10000] __attribute__((aligned(16)));   // the game's program and data
#define MAIN ((uint64_t)(uintptr_t)img)
#include "../runtime/squad_view.c"

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) { (void)c, (void)fn, (void)n; return 1; }   // every object is of the class asked for
void *mem_kernel_alloc(uint64_t n, uint64_t align) { (void)n, (void)align; return NULL; }
int battle_actor_pilots(BattlePilot out[BATTLE_PARTY]) { (void)out; return 0; }
static uint8_t foe_[0x400] __attribute__((aligned(16))), parts_[0x100] __attribute__((aligned(16))), other_[0x4000] __attribute__((aligned(16))), part_[4][0x4f0] __attribute__((aligned(16)));
uint64_t squad_ai_actor(uint32_t h) { return h ? (uint64_t)(uintptr_t)foe_ : 0; }
int squad_position_side(int art) { (void)art; return 0; }
uint64_t squad_ai_controlled(void) { return 0; }
static uint64_t hired;
uint64_t squad_ai_hired(uint64_t a) { return a == 5 ? hired : 0; }
uint16_t squad_ai_row(uint64_t a) { return a ? SQUAD_HIRED + 1 : 0; }
static int fighting;
int squad_ai_fighting(uint64_t a) { (void)a; return fighting; }
void squad_ai_palette(Cpu *c, uint64_t a, int art[SQUAD_SLOTS], uint32_t no[SQUAD_SLOTS]) { (void)c, (void)a, memset(art, 0, SQUAD_SLOTS * sizeof *art), memset(no, 0, SQUAD_SLOTS * sizeof *no); }
int squad_ai_recast(uint64_t a, int art) { (void)a, (void)art; return 0; }
int squad_ai_art_info(int art, SquadArtInfo *out) { (void)art, (void)out; return 0; }
void squad_ai_weapon_types(const int row[2], int cls, int out[2]) { out[0] = row[0] + cls, out[1] = row[1]; }

int main(void) {
    for (int n = 1; n <= 40; n++)
        for (int a = 1; a <= n; a++)   // the handles are 1.. by distance; b: every other one, the same one, or none
            for (int b = 0; b <= n; b++) {
                Fighter foe[FIGHTERS];
                int seen[FIGHTERS + 1] = {0}, first[FIGHTERS + 1] = {0};
                for (int i = 0; i < n; i++) foe[i] = (Fighter){.handle = (uint32_t)(n - i), .d = (float)(n - i)};   // the farthest first
                order_foes(foe, n, (uint32_t)a, (uint32_t)b);
                for (int i = 0; i < n; i++) seen[foe[i].handle]++, first[foe[i].handle] |= i < SQUAD_FOES;
                int once = 1;
                for (int h = 1; h <= n; h++) once &= seen[h] == 1;
                CHECK(once, "%d foes, %d and %d wanted: one is lost or there twice", n, a, b);
                CHECK(first[a] && (!b || first[b]), "%d foes, %d and %d wanted: left out", n, a, b);
                CHECK(foe[0].handle == 1 && (n < 14 || first[14]), "%d foes, %d and %d wanted: the nearest", n, a, b);
            }
    // the parts of a foe: HP left, of how many, what each hangs under (from 1, 0 nothing)
    #define PUT(type, base, off, v) (*(type *)(void *)((base) + (off)) = (v))
    static const struct { int hp[4], max[4], under[4], best; } body[] = {
        {{100, 90, 80, 100}, {100, 100, 100, 100}, {0}, 3}, {{500, 90, 0, 100}, {5000, 100, 100, 100}, {0}, 1},   // in percent, not in HP; one is gone
        {{100, 10, 90, 100}, {100, 100, 100, 100}, {0, 1}, 3}, {{0, 10, 90, 100}, {100, 100, 100, 100}, {0, 1}, 2},   // closed under the first; open once that is gone
        {{0, 0, 0, 0}, {100, 100, 100, 100}, {0}, 0}};
    PUT(uint8_t, foe_, 0xb4, 5), PUT(uint64_t, foe_, 0x200, (uint64_t)(uintptr_t)other_);
    PUT(uint64_t, foe_, 0x208, (uint64_t)(uintptr_t)parts_), PUT(uint64_t, parts_, 0xd0, (uint64_t)(uintptr_t)part_), PUT(uint32_t, parts_, 0xd8, 4);
    for (int k = 0; k < (int)(sizeof body / sizeof *body); k++) {
        for (int i = 0; i < 4; i++)
            PUT(int, part_[i], 0xc, body[k].hp[i]), PUT(int, part_[i], 0x10, body[k].max[i]), PUT(uint8_t, part_[i], 0x24, (uint8_t)body[k].under[i]);
        const int part = squad_view_part(NULL, 1);
        CHECK(part == body[k].best, "body %d: part %d, not %d", k, part, body[k].best);
    }
    CHECK(!squad_view_part(NULL, 0), "a foe that is gone");
    // whose weapons: the save's record of the character, a hired avatar's own
    static uint8_t rec[2][0x348], save[0xf8 + 2 * 0x7f8];
    #define WEARS(r, a, b, cls) (PUT(uint16_t, r, 0x80, a), PUT(uint16_t, r, 0xb4, (b) | 0xe000), PUT(uint32_t, r, 0x2f0, cls))
    WEARS(save + 0xf8, 1, 2, 0), WEARS(save + 0xf8 + 0x7f8, 3, 4, 0), WEARS(rec[0], 6, 7, 1);
    hired = (uint64_t)(uintptr_t)rec[0], PUT(uint64_t, img, GAMEDATA, (uint64_t)(uintptr_t)save);
    static const struct { uint64_t actor; uint16_t row; uint8_t type[2]; } worn[] = {{4, 0, {1, 2}}, {4, 1, {3, 4}}, {5, SQUAD_HIRED, {7, 7}}, {4, SQUAD_HIRED, {0}}, {4, 30, {0}}};
    for (int k = 0; k < (int)(sizeof worn / sizeof *worn); k++) {
        uint8_t type[2];
        squad_view_weapons(&(SquadMember){.actor = worn[k].actor, .row = worn[k].row}, type);
        CHECK(!memcmp(type, worn[k].type, 2), "character %d wears %d and %d", worn[k].row, type[0], type[1]);
    }
    // who is in the fight: a member by the number squad_ai_row gives, not by the actor's own
    static uint8_t reg[0x200] __attribute__((aligned(16))), group[0x100] __attribute__((aligned(16))), head[16] __attribute__((aligned(16))),
                   node[32] __attribute__((aligned(16))), methods[0x300] __attribute__((aligned(16)));
    #define PTR(x) ((uint64_t)(uintptr_t)(x))
    PUT(uint64_t, img, REGISTRY_GOT, PTR(reg)), PUT(uint64_t, reg, 0x70, PTR(group)), PUT(uint32_t, group, 0x84, GROUP_PARTY), PUT(uint64_t, group, 0x20, PTR(head));
    PUT(uint64_t, head, 0, PTR(node)), PUT(uint64_t, node, 0, PTR(head)), PUT(uint32_t, node, 0x10, 1), PUT(uint64_t, other_, 0, PTR(methods));
    PUT(uint8_t, foe_, 0xb4, SQUAD_ON_FOOT), PUT(uint16_t, foe_, 0x28c, 0), PUT(uint16_t, foe_, 0x28e, 1), fighting = 1;
    static SquadFight fight;
    static SquadSelf self;
    CHECK(squad_view(NULL, &(SquadMember){.ai = PTR(other_), .actor = PTR(foe_), .row = SQUAD_HIRED + 1, .pos = 1, .kind = SQUAD_ON_FOOT}, (uint8_t[2]){1, 2}, &fight, &self), "the member is seen");
    CHECK(fight.mate[1].flags & MATE_HERE && fight.mate[1].row == SQUAD_HIRED + 1 && !fight.mate[0].flags, "the hired one is number %d", fight.mate[1].row);
    printf("squad_view_check: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
