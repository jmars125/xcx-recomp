// runtime/squad_ai.c without the game: what the hooks' followers get and what the game gets back, registers included, and what its target,
// down and Overdrive calls hand to the game. Built and run by
// tests/squad_exec_test.py.
#include <stdint.h>
#include <stdio.h>
static uint8_t img[0x1f91000] __attribute__((aligned(16)));   // the game's program and data
#define MAIN ((uint64_t)(uintptr_t)img)
#include "../runtime/squad_ai.c"

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define PUT(type, base, off, v) (*(type *)(void *)((base) + (off)) = (v))

static uint8_t table[0x400] __attribute__((aligned(16))), ai[0x40] __attribute__((aligned(16))), actor[0x400] __attribute__((aligned(16))), cell[16] __attribute__((aligned(16)));
static uint64_t returned;   // where the game was told of the script's return value, and with what
static int calls, type, value;
// a foe and its battle object, for the target and Overdrive calls
enum { IS_DOWN = 0x5151, FOE = 7u << 19 | 6 };
static uint8_t foe[0x400] __attribute__((aligned(16))), battle[0x20] __attribute__((aligned(16))), own[0x20] __attribute__((aligned(16)));
static uint64_t methods[0x60];
static int downs, own_downs, od, switches, od_asked, refuses;
int g_test_hooks;
uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    va_list a;
    va_start(a, n);
    const uint64_t x0 = va_arg(a, uint64_t), x1 = n > 1 ? va_arg(a, uint64_t) : 0;
    va_end(a);
    if (fn == MAIN + IS_CLASS) return (x0 == (uint64_t)(uintptr_t)battle || x0 == (uint64_t)(uintptr_t)own) && x1 == 0x26;
    if (fn == IS_DOWN) return (uint64_t)(x0 == (uint64_t)(uintptr_t)battle ? downs : own_downs);
    if (fn == MAIN + OVERDRIVE_READY) { od_asked = (int)x1; return x0 == 0x1234 ? (uint64_t)od : 0; }
    if (fn == MAIN + SET_TARGET) {   // x1: a pointer to the handle
        switches++;
        if (!refuses) PUT(uint32_t, (uint8_t *)(uintptr_t)x0, 0x138, *(const uint32_t *)(uintptr_t)x1);
        return 0;
    }
    returned = x0;
    const uint8_t *v = (const uint8_t *)(uintptr_t)x1;
    calls += fn == MAIN + SCRIPT_RETURN, type = v[0], value = v[4], c->x[0] = 77;
    return 0;
}
void *mem_kernel_alloc(uint64_t n, uint64_t align) { (void)n, (void)align; return cell; }
uint64_t kern_now_ns(void) { return 1; }
uint32_t plat_thread_id(void) { return 1; }
unsigned sim_table_number(uint32_t id) { (void)id; return ~0u; }
int rt_world_loaded(void) { return 0; }
void rt_log(const char *fmt, ...) { (void)fmt; }
const char *cfg_get(const char *k) { (void)k; return NULL; }

static int says, seen_act, seen_arg, seen_pos, seen_row;
static void mess(Cpu *c) { for (int i = 0; i < 31; i++) c->x[i] = 0xdead; memset(c->v, 0xee, sizeof c->v[0] * 8); }
static void tick(Cpu *c, const SquadMember *m) { seen_pos = m ? m->pos : -1, seen_row = m ? m->row : -1, mess(c); }
static int reserve(Cpu *c, const SquadMember *m, int act, uint32_t arg) { seen_pos = m ? m->pos : -1, seen_act = act, seen_arg = (int)arg, mess(c); return says; }
static int retarget(Cpu *c, const SquadMember *m) { seen_pos = m->pos, mess(c); return says; }
static uint32_t part(uint64_t a, uint32_t p) { return a == (uint64_t)(uintptr_t)actor ? p + 2 : p; }

static Cpu cpu;
static void regs(uint64_t x0, uint64_t x1, uint64_t x2) {
    memset(&cpu, 0, sizeof cpu);
    for (int i = 0; i < 31; i++) cpu.x[i] = 100 + (uint64_t)i;
    cpu.x[0] = x0, cpu.x[1] = x1, cpu.x[2] = x2, seen_pos = -2, calls = 0;
}
static int kept(int from) {
    for (int i = from; i < 31; i++)
        if (cpu.x[i] != 100 + (uint64_t)i) return 0;
    return !cpu.v[0] && !cpu.v[7];
}

int main(void) {
    const uint64_t a = (uint64_t)(uintptr_t)ai, me = (uint64_t)(uintptr_t)actor;
    PUT(uint64_t, img, HANDLES_GOT, (uint64_t)(uintptr_t)table), PUT(uint32_t, table, 0x18 + 0x20, 5), PUT(uint64_t, table, 0x18 + 0x10, me);
    PUT(uint32_t, ai, 8, 1u << 19 | 5), PUT(uint8_t, actor, 0xb4, SQUAD_ON_FOOT), PUT(uint16_t, actor, 0x28e, 2);
    static const SquadFollower f = {.tick = tick, .reserve = reserve, .retarget = retarget, .part = part};
    const int id = squad_ai_follow(&f);
    says = 1, regs(a, 213, 4);
    rt_squad_ai_tick(&cpu), rt_squad_ai_part(&cpu);
    CHECK(!rt_squad_ai_reserve(&cpu) && !rt_squad_ai_retarget(&cpu, 0) && seen_pos == -2 && cpu.x[1] == 213 && kept(3), "nobody is told anything while the follower is off");
    squad_ai_active(id, 1);

    regs(1, a, 3), rt_squad_ai_tick(&cpu);
    CHECK(seen_pos == 2 && cpu.x[0] == 1 && cpu.x[1] == a && cpu.x[2] == 3 && kept(3), "the tick leaves the registers as they were");
    regs(1, 0, 3), rt_squad_ai_tick(&cpu);
    CHECK(seen_pos == -1, "a foe's: no member");
    for (says = 0; says < 2; says++) {
        regs(a, 213, 4);
        CHECK(rt_squad_ai_reserve(&cpu) == says && seen_act == 213 && seen_arg == 4 && cpu.x[0] == a && cpu.x[1] == 213 && cpu.x[2] == 4 && kept(3), "a request (%d)", says);
    }
    says = 0, regs(8, a, 3);
    CHECK(!rt_squad_ai_retarget(&cpu, 0) && !calls && cpu.x[0] == 8 && cpu.x[1] == a && kept(3), "the game picks the target: as if nobody had looked");
    says = 1, regs(8, a, 3);
    CHECK(rt_squad_ai_retarget(&cpu, 0) && calls == 1 && returned == 8 && type == 3 && value == 1 && cpu.x[0] == 1, "ChoiceTarget is skipped: the script hears that one was found");
    for (int native = 1; native < 3; native++) {
        regs(8, a, 3);
        CHECK(rt_squad_ai_retarget(&cpu, native) && !calls && !cpu.x[0], "the other two hand the script nothing (%d)", native);
    }
    regs(8, 0, 3);
    CHECK(!rt_squad_ai_retarget(&cpu, 0) && seen_pos == -2, "not a member");
    regs(me, 5, 3), rt_squad_ai_part(&cpu);
    CHECK(cpu.x[0] == me && cpu.x[1] == 7 && cpu.x[2] == 3 && kept(3), "the part is the follower's, and nothing else changes");

    // who a member is: a hired avatar has the number of the player's own, and the record of its place tells them apart
    static uint8_t records[0x510 + 6 * 0x748];
    PUT(uint16_t, actor, 0x28c, 11);
    CHECK(squad_ai_row(me) == 11 && !squad_ai_hired(me), "no records yet: the actor's own");
    PUT(uint64_t, img, RECORDS, (uint64_t)(uintptr_t)records), PUT(uint8_t, records, 0x510 + 2 * 0x748 + 0x78, 2), PUT(uint8_t, records, 0x510 + 2 * 0x748 + 0x79, 1);
    CHECK(squad_ai_row(me) == 11 && !squad_ai_hired(me), "a character of the story");
    PUT(uint16_t, actor, 0x28c, 0), PUT(uint8_t, records, 0x510 + 2 * 0x748 + 0x78, 3);
    CHECK(squad_ai_row(me) == SQUAD_HIRED + 1 && squad_ai_hired(me) == (uint64_t)(uintptr_t)records + 0x510 + 2 * 0x748, "the second of the hired");
    regs(1, a, 3), rt_squad_ai_tick(&cpu);
    CHECK(seen_row == SQUAD_HIRED + 1, "and so the followers are told: %d", seen_row);
    PUT(uint8_t, records, 0x3a + 2 * 0xb0, 0x22);
    CHECK(squad_ai_row(me) == SQUAD_OTHER && !squad_ai_hired(me), "who came with another player, whatever their own number");
    PUT(uint8_t, records, 0x3a + 2 * 0xb0, 2);
    PUT(uint16_t, actor, 0x28e, 1);
    CHECK(!squad_ai_row(me) && !squad_ai_hired(me), "another place than the hired one's");
    PUT(uint16_t, actor, 0x28e, 5), PUT(uint8_t, records, 0x510 + 5 * 0x748 + 0x78, 3);
    CHECK(!squad_ai_hired(me) && !squad_ai_hired(0), "no place of the party, nobody");
    PUT(uint16_t, actor, 0x28e, 2), PUT(uint16_t, actor, 0x28c, 40), PUT(uint8_t, actor, 0xb4, SQUAD_SKELL);
    CHECK(squad_ai_row(me) == 40 && !squad_ai_hired(me), "in a Skell it is the frame, whoever sits in it");
    PUT(uint8_t, actor, 0xb4, SQUAD_ON_FOOT), PUT(uint16_t, actor, 0x28c, 0);

    // what a mod's orders ask of the game
    const uint64_t it = (uint64_t)(uintptr_t)foe;
    PUT(uint32_t, table, 7 * 0x18 + 0x20, 6), PUT(uint64_t, table, 7 * 0x18 + 0x10, it);
    methods[0x298 / 8] = IS_DOWN, PUT(uint64_t, battle, 0, (uint64_t)(uintptr_t)methods), PUT(uint64_t, own, 0, (uint64_t)(uintptr_t)methods);
    PUT(uint64_t, foe, 0x200, (uint64_t)(uintptr_t)battle), PUT(uint64_t, actor, 0x200, (uint64_t)(uintptr_t)own);
    PUT(uint8_t, foe, 0xb4, 5), PUT(uint16_t, foe, 0xb6, 0x20);
    #define TARGET (*(uint32_t *)(void *)(actor + 0x138))
    CHECK(squad_ai_stands(&cpu, FOE) && squad_ai_set_target(&cpu, me, FOE) && TARGET == FOE && switches == 1, "a foe that fights becomes the target");
    for (int k = 0; k < 5; k++) {
        TARGET = 1, switches = 0;
        downs = k == 0;                                         // down
        PUT(uint16_t, foe, 0xb6, k == 1 ? 0 : 0x20);            // not in the fight
        PUT(uint8_t, foe, 0xb4, k == 2 ? SQUAD_ON_FOOT : 5);    // no foe
        PUT(uint32_t, table, 7 * 0x18 + 0x20, k == 3 ? 9 : 6);  // gone: its place is another's
        CHECK(!squad_ai_set_target(&cpu, k == 4 ? 0 : me, FOE) && TARGET == 1 && !switches, "one that is down, out of the fight, no foe or gone is refused, and so is nobody's target (%d)", k);
    }
    refuses = 1;
    CHECK(!squad_ai_set_target(&cpu, me, FOE) && switches == 1, "the game may refuse too, and that is told");
    refuses = 0;
    CHECK(!squad_ai_down(&cpu, me) && !squad_ai_down(&cpu, 0), "the member stands");
    own_downs = 1;
    CHECK(squad_ai_down(&cpu, me) && !squad_ai_down(&cpu, it), "and is down when the game says so of it");
    od = 1;
    CHECK(!squad_ai_overdrive_ready(&cpu, me), "no Overdrive table, no Overdrive");
    PUT(uint64_t, img, OVERDRIVE_TABLE, 0x1234);
    CHECK(squad_ai_overdrive_ready(&cpu, me) && od_asked == 2, "asked by the member's place in the party");
    od = 2;
    CHECK(!squad_ai_overdrive_ready(&cpu, me), "only bit 0 counts");
    od = 1, PUT(uint8_t, actor, 0xb4, SQUAD_SKELL);
    CHECK(!squad_ai_overdrive_ready(&cpu, me) && !squad_ai_overdrive_ready(&cpu, 0), "never in a Skell");
    printf("squad_hooks_check: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
