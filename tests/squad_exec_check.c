// runtime/squad_exec.c without the game: the game's AI objects are plain memory here, its calls are stubs. What happens to an order once it
// is queued, what the game's own requests get, walks to an art's reach, holds on a foe, sides and parts. Built and run by tests/squad_exec_test.py.
#include <stdarg.h>
#include <stdio.h>
#include "../runtime/squad_exec.c"

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint8_t ai[0x400] __attribute__((aligned(16))), actor[0x400] __attribute__((aligned(16))), foes[SQUAD_FOES][16];
static uint64_t clock_ns = 1000000000000ull;
static int foe_n = 2;
static uint32_t far_at[2];   // palette slots out of reach at each foe
static uint32_t barred;      // palette slots with something else in the way
static uint32_t objections, blocked, logged;   // blocked: palette slots with an objection of their own
static int recast = 1, tp = 3000, asked_n, active, elsewhere, take = 1, sees = 1, inside;
static int go = 1, rounds, sides, place_art, place_ahead, place_queued, place_used, place_kept, place_walks, reached, dropped, od_ready = 1, foe_ok = 1, fighting = 1, down, break_part = 3;
static float away = 20;
static int turns;   // how often the target was set
static uint8_t foe_flags;   // the second foe's
static SquadAnswer answer;
static SquadSelf seen;
static const SquadFollower *hook;
static SquadMember m;
int g_test_hooks = 1;

#define AT(p, off) (*(uint32_t *)((p) + (off)))
static uint32_t against(int slot) {
    const uint32_t t = AT(actor, 0x138) - 101;
    return (blocked >> slot & 1) || (t < 2 && far_at[t] >> slot & 1) ? SQUAD_OUT_OF_REACH : barred >> slot & 1 ? SQUAD_STATE : objections;
}
uint64_t kern_now_ns(void) { return clock_ns += 1000; }   // no two reads alike, as in the game
void rt_log(const char *fmt, ...) { (void)fmt, logged++; }
const char *cfg_get(const char *k) { return strcmp(k, "XCX_SQUAD_PERF") ? NULL : "2"; }   // the counters and the trace run along
int squad_ai_follow(const SquadFollower *f) { hook = f; return 0; }
void squad_ai_active(int id, int on) { (void)id, active = on; }
void squad_ai_queue(Cpu *c, uint64_t a, int act, uint32_t a2, uint32_t a3, uint32_t a4) {
    (void)c, (void)a, (void)a3, (void)a4;
    AT(ai, SQUAD_AI_QUEUED) = (uint32_t)act, AT(ai, SQUAD_AI_QUEUED_SLOT) = a2;
}
int squad_ai_recast(uint64_t a, int art) { (void)a, (void)art; return recast; }
int squad_view(Cpu *c, const SquadMember *q, const uint8_t w[2], SquadFight *f, SquadSelf *s) {
    (void)w;
    memset(f, 0, sizeof *f);
    if (inside) hook->tick(c, &m), hook->reserve(c, &m, SQUAD_ACT_ART, 1);   // game code that a read calls comes back in
    f->foes = (uint8_t)foe_n, f->foe[1].flags = foe_flags;
    for (int i = 0; i < foe_n; i++) f->foe[i].handle = 101 + (uint32_t)i;
    for (int i = 0; i < SQUAD_SLOTS; i++)   // art 57 costs TP
        s->slot[i] = (SquadSlot){.art = (uint16_t)(50 + i), .tp = i == 7 ? 1000 : 0, .objections = (uint16_t)against(i), .charge = (int8_t)recast,
                                 .side = i == 2 ? SLOT_BACK : i == 3 ? SLOT_SIDE : SLOT_ANYWHERE};
    s->me = q->pos, f->mate[q->pos].tp = (int16_t)tp;
    return sees;
}
void squad_view_weapons(const SquadMember *q, uint8_t out[2]) { (void)q, out[0] = out[1] = 1; }
uint64_t squad_ai_actor(uint32_t h) { return h >= 101 && h < 101 + (uint32_t)foe_n ? (uint64_t)(uintptr_t)foes[h - 101] : 0; }
int squad_ai_fighting(uint64_t a) { (void)a; return fighting; }
int squad_ai_down(Cpu *c, uint64_t a) { (void)c, (void)a; return down; }
int squad_ai_stands(Cpu *c, uint32_t h) { (void)c; return foe_ok && squad_ai_actor(h); }
int squad_ai_overdrive_ready(Cpu *c, uint64_t a) { (void)c, (void)a; return od_ready; }
int squad_ai_set_target(Cpu *c, uint64_t a, uint32_t h) { (void)a; if (!squad_ai_stands(c, h)) return 0; AT(actor, 0x138) = h, turns++; return 1; }
void squad_ai_palette(Cpu *c, uint64_t a, int art[SQUAD_SLOTS], uint32_t no[SQUAD_SLOTS]) {
    (void)c, (void)a;
    for (int i = 0; i < SQUAD_SLOTS; i++) art[i] = 50 + i, no[i] = against(i);
}
int squad_view_part(Cpu *c, uint32_t foe) { (void)c, (void)foe; return break_part; }
float squad_view_distance(uint64_t a, uint64_t b) { (void)a, (void)b; return away; }
void squad_position_round(uint64_t a, int s) { (void)a, rounds++, sides = s; }
int squad_position_ask(uint64_t a, uint64_t me, int art, int ahead) {   // arts 52 and 53 have a side
    (void)a, (void)me;
    if (art != 52 && art != 53) return 1;
    place_art = art, place_ahead = ahead;
    return go || ahead;
}
void squad_position_queued(uint64_t a, uint64_t me, int art) { (void)a, (void)me, place_queued = art; }
void squad_position_used(uint64_t a, int art) { (void)a, place_used = art; }
void squad_position_keep(uint64_t a, uint64_t me, int art, int walks) { (void)a, (void)me, place_kept = art, place_walks = walks; }
void squad_position_reach(uint64_t a) { (void)a, reached++; }
void squad_position_drop(uint64_t a) { (void)a, dropped++; }
int coop_players_elsewhere(uint64_t a) { (void)a; return elsewhere; }

static int chooser_stub(const SquadFight *f, SquadSelf *s, SquadAnswer *out) { (void)f; if (take > 0) squad_choice_recent(s, take); asked_n++, seen = *s, *out = answer; return take; }
static void ticks(int n) { while (n--) clock_ns += 17300000, hook->tick(NULL, &m); }   // 57.8 a second: a question every tenth
static void later(void) { clock_ns += ASK_NS; }
static void answers(int n, SquadOrder a, SquadOrder b) { memset(&answer, 0, sizeof answer); answer.n = (uint8_t)n, answer.order[0] = a, answer.order[1] = b; }
static void fresh(void) {
    memset(ai, 0, sizeof ai), memset(actor, 0, sizeof actor), memset(drives, 0, sizeof drives);
    m = (SquadMember){.ai = (uint64_t)(uintptr_t)ai, .actor = (uint64_t)(uintptr_t)actor, .row = 12, .pos = 1, .kind = SQUAD_ON_FOOT, .fighting = 1};
    AT(ai, SQUAD_AI_RESCUE) = (uint32_t)-1, AT(actor, 0x138) = 101;
    away = 20, go = od_ready = foe_ok = fighting = 1, break_part = 3;
    rounds = sides = place_art = place_ahead = place_queued = place_used = place_kept = place_walks = reached = dropped = down = 0;
    objections = blocked = barred = far_at[0] = far_at[1] = foe_flags = 0, turns = 0, foe_n = 2, recast = 1, tp = 3000, asked_n = elsewhere = inside = 0, take = sees = 1;
    answers(0, (SquadOrder){0}, (SquadOrder){0});
}
static int request(int act, int arg) { return hook->reserve(NULL, &m, act, (uint32_t)arg); }
static void begins(int slot) { AT(ai, SQUAD_AI_QUEUED) = 0, AT(ai, SQUAD_AI_ACT) = SQUAD_ACT_ART, AT(ai, SQUAD_AI_ACT_SLOT) = (uint32_t)slot; }
static const SquadOrder NONE, ART2 = {.tag = 3, .kind = ORDER_ART, .foe = -1, .slots = 1 << 2}, ART5 = {.tag = 4, .kind = ORDER_ART, .foe = -1, .slots = 1 << 5};

// The character the player controls: squad_control.c stands in here.
static int runs, way, fires, fire_ok = 1, keeps, ends, stepped, wanted, game_may;
static uint32_t picked;
static void (*take_it_back)(void);
void squad_control_step(Cpu *c, const SquadMember *q, int who, int game_picks, void (*cancel)(void)) {
    (void)c, stepped++, wanted = who, game_may = game_picks, take_it_back = cancel;
    if (!who || !q->fighting) squad_control_end(c, ""); else if (!runs) runs = 1, way = CONTROL_AI;
}
void squad_control_end(Cpu *c, const char *why) { (void)c, (void)why; if (runs) runs = 0, way = CONTROL_WAIT, ends++, take_it_back(); }
void squad_control_trace(int on) { (void)on; }
int squad_control_running(void) { return runs; }
int squad_control_route(void) { return way; }
int squad_control_fire(Cpu *c, int slot) { (void)c, (void)slot; fires++; return fire_ok; }
static int own_request;
int squad_control_queues(void) { return own_request; }
int squad_control_keeps(int act) { return keeps && act == SQUAD_ACT_ART; }
static int picks;
int squad_control_picking(Cpu *c) { (void)c; return picks; }
uint32_t squad_control_foe(void) { return picked; }
static void leader(void) {
    fresh(), m.pos = 0, m.controlled = 1;
    runs = way = fires = keeps = ends = stepped = wanted = game_may = picks = 0, fire_ok = 1, picked = 0;
}

static void the_players_own(void) {
    Drive *d = &drives[0];
    squad_choose(NULL, CHOOSE_PLAYER), leader(), answers(1, ART2, NONE), ticks(40);
    CHECK(!asked_n && !stepped && !runs && !request(SQUAD_ACT_ART, 1) && !squad_choice_drives(m.ai), "with mods for the squad only nobody is asked about them");
    fresh(), answers(1, ART2, NONE), ticks(20);
    CHECK(asked_n, "but about a member");
    squad_choose(chooser_stub, CHOOSE_PLAYER), squad_choose(NULL, CHOOSE_SQUAD), fresh(), answers(1, ART2, NONE), ticks(20);
    CHECK(!asked_n && !request(SQUAD_ACT_ART, 1), "and the other way round");
    leader(), answers(1, ART2, NONE), take = 0, ticks(40);
    CHECK(asked_n >= 3 && !runs && !d->pend && !d->driven, "asked, and passed");
    CHECK(!request(SQUAD_ACT_ART, 1) && !request(SQUAD_ACT_OVERDRIVE, 80) && !squad_choice_drives(m.ai), "and nothing of theirs is held back");
    squad_choose(chooser_stub, CHOOSE_SQUAD | CHOOSE_PLAYER), leader(), answers(1, ART2, NONE), answer.zero[0] = 1, ticks(20);
    CHECK(!runs, "a value this game doesn't know: a pass");
    #define DRIVEN(n_, a_, b_) (leader(), answers(n_, a_, b_), ticks(11))
    DRIVEN(1, ART2, NONE);
    CHECK(runs && !d->pend && wanted && squad_choice_drives(m.ai), "taken on: driven from the next step");
    ticks(10);
    CHECK(d->pend && !d->fired && AT(ai, SQUAD_AI_QUEUED) == SQUAD_ACT_ART && !fires, "then by its orders, as a member");
    take = 0, ticks(10);
    CHECK(!runs && ends == 1 && !d->pend && !AT(ai, SQUAD_AI_QUEUED), "asked also while an act waits: given back in the step it passes");

    const SquadOrder aimed = {.tag = 3, .kind = ORDER_ART, .foe = 1, .slots = 1 << 5, .part = ORDER_PART_BODY};
    DRIVEN(1, aimed, NONE), ticks(10);
    CHECK(d->pend && d->foe == 102 && hook->part(m.actor, 5) == 0, "an order with a foe and a part");
    take = 0;
    for (int n = asked_n; asked_n == n;) ticks(1);
    CHECK(!runs && ends == 1 && !d->foe && hook->part(m.actor, 5) == 5, "all of it let go in that very step");

    // the player picks another foe while an order for this one is under way
    const SquadOrder far = {.tag = 3, .kind = ORDER_ART, .foe = 0, .slots = 1 << 5};
    DRIVEN(1, far, NONE), far_at[0] = 1 << 5, ticks(11);
    CHECK(d->walk && d->bound == 101 && d->foe == 101, "walks in at the foe its order names");
    ticks(2), AT(actor, 0x138) = 102, picked = 102, ticks(1);
    CHECK(AT(actor, 0x138) == 102 && !d->walk && !d->foe, "the pick stands from the first step, and that walk is over");
    DRIVEN(1, far, NONE), ticks(11);
    CHECK(d->pend && !d->walk && AT(ai, SQUAD_AI_QUEUED) == SQUAD_ACT_ART, "an art waits for that foe");
    ticks(2), AT(actor, 0x138) = 102, picked = 102, ticks(1);
    CHECK(!d->pend && !AT(ai, SQUAD_AI_QUEUED), "it is taken back, not used on the foe the player picked");
    DRIVEN(1, ART5, NONE), ticks(11), AT(actor, 0x138) = 102, picked = 102, ticks(1);
    CHECK(d->pend, "one for whichever foe is the target goes on");

    const SquadOrder behind = {.tag = 3, .kind = ORDER_ART, .foe = 0, .slots = 1 << 5}, side = {.tag = 5, .kind = ORDER_ART, .foe = 1, .slots = 1 << 2};
    DRIVEN(1, behind, NONE), ticks(11), begins(5), ticks(1);
    CHECK(!d->pend && d->used == 1, "used on the first foe");
    AT(actor, 0x138) = 102, picked = 102, go = 0, answers(1, side, NONE), ticks(11), dropped = 0, ticks(9);
    CHECK(place_art == 52 && !dropped, "an act that is over takes nothing back: on its way behind the picked foe (%d)", dropped);

    // mods for the squad come and go
    DRIVEN(1, ART2, NONE), ticks(11), squad_choose(chooser_stub, CHOOSE_SQUAD), ticks(1);
    CHECK(runs && !ends && d->pend, "the player's character stays with its own mod");
    squad_choose(chooser_stub, CHOOSE_PLAYER), ticks(1);
    CHECK(ends == 1 && !d->pend, "another one for it starts afresh");
    fresh(), answers(1, (SquadOrder){.tag = 5, .kind = ORDER_HOLD, .foe = 1}, NONE), ticks(11), squad_choose(chooser_stub, CHOOSE_PLAYER), ticks(1);
    CHECK(drives[1].foe == 102 && hook->retarget(NULL, &m), "and a member with theirs");
    squad_choose(chooser_stub, CHOOSE_SQUAD);
    CHECK(!hook->retarget(NULL, &m), "until theirs changes");
    ticks(1);

    // the game's revive waits in the queue of the AI that drives
    DRIVEN(1, ((SquadOrder){.tag = 3, .kind = ORDER_GAME, .foe = -1}), NONE), ticks(11), AT(ai, SQUAD_AI_QUEUED) = SQUAD_ACT_REVIVE, ticks(11);
    CHECK(runs, "goes on");
    take = 0, ticks(11);
    CHECK(!runs && ends == 1, "a pass is heard all the same");
    leader(), answers(1, (SquadOrder){.tag = 3, .kind = ORDER_GAME, .foe = -1}, NONE), ticks(31);
    CHECK(d->game && !request(SQUAD_ACT_ART, 5), "the game's own arts go out");
    take = 0, ticks(11), take = 1, answers(1, ART2, NONE), way = CONTROL_WAIT;
    for (int n = asked_n; asked_n == n;) ticks(1);
    ticks(1);
    CHECK(runs && !d->game && request(SQUAD_ACT_ART, 5), "not any more under an answer that has none for them");

    // the player steers
    DRIVEN(1, ART2, NONE), way = CONTROL_PALETTE, ticks(10);
    CHECK(fires == 1 && d->pend && d->fired && !AT(ai, SQUAD_AI_QUEUED), "the art goes out through the palette");
    ticks(10);
    CHECK(fires == 1 && d->pend, "once, while it takes to show");
    recast = 0, ticks(1);
    CHECK(!d->pend && d->used == 1, "used");
    recast = 1, ticks(10), ticks(35);
    CHECK(d->thrown == 1 && fires >= 2, "one nothing came of is thrown away, and the next goes out");
    DRIVEN(2, ART2, ART5), way = CONTROL_PALETTE, fire_ok = 0, ticks(10);
    CHECK(fires == 2 && !d->pend, "refused by the palette: the next order");
    DRIVEN(3, ART2, ART5), answer.order[2] = ART2, way = CONTROL_PALETTE, fire_ok = 0, ticks(10);
    CHECK(fires == 2, "a slot refused in this question isn't tried again (%d)", fires);
    DRIVEN(1, ART2, NONE), way = CONTROL_PALETTE, objections = SQUAD_OUT_OF_REACH, go = 0, ticks(10);
    CHECK(fires == 1 && !d->walk && !place_art, "no walk and no side");
    static const SquadOrder NOT[] = {{.tag = 6, .kind = ORDER_REVIVE, .foe = -1}, {.tag = 6, .kind = ORDER_OVERDRIVE, .foe = -1}, {.tag = 6, .kind = ORDER_STAND, .foe = -1, .slots = 1 << 2}};
    for (int k = 0; k < 3; k++) {
        DRIVEN(2, NOT[k], ART5), AT(ai, SQUAD_AI_RESCUE) = 1, way = CONTROL_PALETTE, ticks(10);
        CHECK(fires == 1 && d->fired && d->slot == 5 && !place_art, "what needs the AI waits, the next order goes (%d)", k);
    }
    DRIVEN(1, ART2, NONE), way = CONTROL_PALETTE, AT(ai, SQUAD_AI_QUEUED) = SQUAD_ACT_REVIVE, ticks(10);
    CHECK(fires == 1, "a revive in the queue of an AI that is held is in nobody's way");
    DRIVEN(1, ART2, NONE), way = CONTROL_WAIT, ticks(30);
    CHECK(!fires && !d->pend && d->driven && asked_n >= 4, "the player's own art goes first: nothing goes out, but it is asked who wants them");
    const SquadOrder game = {.tag = 7, .kind = ORDER_GAME, .foe = -1};
    DRIVEN(1, game, NONE), ticks(10);
    CHECK(game_may || (ticks(1), game_may), "its AI may choose");
    CHECK(!request(SQUAD_ACT_ART, 4) && !fires, "released: through its own queue");
    way = CONTROL_PALETTE;
    CHECK(request(SQUAD_ACT_ART, 4) == 1 && fires == 1, "steered: through the palette");
    keeps = 1;
    CHECK(request(SQUAD_ACT_ART, 4) == 1 && fires == 1, "an art the player waits for keeps its place");
    CHECK(!request(SQUAD_ACT_OVERDRIVE, 0), "the player's Overdrive goes before all of it");
    own_request = 1;
    CHECK(!request(SQUAD_ACT_ART, 4) && fires == 1, "and the art the player waits for gets into the queue itself");
    own_request = 0;

    // a chooser that is never reached can't give them back itself
    DRIVEN(1, game, NONE), take = -1, asked_n = 0, ticks(30);
    CHECK(runs && asked_n && asked_n < 7, "a few questions nobody heard: what was decided stays (%d)", asked_n);
    take = 1, ticks(20), take = -1, asked_n = 0, ticks(30);
    CHECK(runs && !ends, "and one that is heard starts the count again");
    ticks(60);
    CHECK(!runs && ends == 1 && !d->driven && !request(SQUAD_ACT_ART, 4), "about a second of them: the player has their character back (%d)", asked_n);
    ticks(60);
    CHECK(!runs && ends == 1, "once");
    take = 1, ticks(20);
    CHECK(runs && d->driven, "heard again: it goes on");
    fresh(), answers(1, game, NONE), ticks(20), take = -1, ticks(200);
    CHECK(drives[m.pos].driven, "a squad member's stays decided");

    // taken back
    DRIVEN(1, ART2, NONE), ticks(10), take_it_back();
    CHECK(!d->pend && !AT(ai, SQUAD_AI_QUEUED), "the stick: what waits comes out of the queue");
    answers(0, NONE, NONE), ticks(10);
    CHECK(seen.recent[0].tag == 0, "and its mod isn't told of an art that never began");
    DRIVEN(1, ART2, NONE), blocked = 1 << 2, ticks(10);
    CHECK(d->walk, "out of reach: walked in for, as a member");
    way = CONTROL_PALETTE, take_it_back();
    CHECK(!d->walk && !d->pend, "until the stick moves");

    // the player's foe
    DRIVEN(1, NONE, NONE), ticks(10);
    CHECK(!hook->retarget(NULL, &m), "the script changes their target");
    picks = 1;
    CHECK(hook->retarget(NULL, &m) == 1, "but not while the player picks one");
    picks = 0;
    const SquadOrder at1 = {.tag = 2, .kind = ORDER_ATTACK, .foe = 1};
    DRIVEN(1, at1, NONE), ticks(10);
    CHECK(d->foe == 102 && AT(actor, 0x138) == 102 && hook->retarget(NULL, &m) == 1, "kept on the order's foe");
    picked = 101, ticks(10);
    CHECK(!d->foe && AT(actor, 0x138) == 101 && hook->retarget(NULL, &m) == 1, "the player picked another: that one stays");
    ticks(30);
    CHECK(AT(actor, 0x138) == 101 && !d->pend, "and the order doesn't pull them away");
    answers(2, at1, ART5), ticks(10);
    CHECK(!d->pend, "attacks only is attacks only, whichever foe it is");
    answers(1, at1, NONE), picked = 0, ticks(10);
    CHECK(d->foe == 102, "until it is out of the fight");
    answer.part = ORDER_PART_BODY, answer.order[0].part = ORDER_PART_BODY, ticks(10);
    CHECK(hook->part(m.actor, 5) == 0, "hits land where the order says");
    take = 0, ticks(10);
    CHECK(!runs && !d->foe && hook->part(m.actor, 5) == 5 && !hook->retarget(NULL, &m), "given back: their target and aim are theirs");
    DRIVEN(1, ART2, NONE), ticks(5), m.fighting = 0, ticks(1);
    CHECK(!runs && ends == 1 && !d->fighting && !d->pend, "the end of the fight");
    for (int k = 0; k < 2; k++) {   // that fight ended between two battle steps; k: a menu lay between
        DRIVEN(1, aimed, NONE), ticks(10), squad_control_end(NULL, "the fight is over"), wanted = take = 0;
        if (k) clock_ns += 5000 * MS;
        ticks(1);
        CHECK(!wanted && !runs && !d->driven && !d->foe && hook->part(m.actor, 5) == 5, "the next one begins with nothing of it (%d)", k);
        take = 1;
    }
    DRIVEN(1, ART2, NONE), squad_choose(NULL, CHOOSE_SQUAD | CHOOSE_PLAYER), ticks(1);
    CHECK(!runs && ends == 1, "nobody chooses any more");
    squad_choose(chooser_stub, CHOOSE_SQUAD | CHOOSE_PLAYER), ticks(1);
}

int main(void) {
    Drive *d = &drives[1];
    squad_choose(NULL, CHOOSE_SQUAD | CHOOSE_PLAYER);
    CHECK(hook && !active, "the hooks are known and off without a chooser");
    squad_choose(chooser_stub, CHOOSE_SQUAD | CHOOSE_PLAYER);
    CHECK(active && !logged, "and go on with one, without a line in the log: it may be inside a question");
    fresh();
    hook->tick(NULL, NULL);   // (a foe's step; the first one after a change starts clean)
    ticks(9);
    CHECK(!asked_n, "not before its time");
    answers(2, ART2, ART5), ticks(1);
    CHECK(asked_n == 1 && d->pend && AT(ai, SQUAD_AI_QUEUED) == SQUAD_ACT_ART && AT(ai, SQUAD_AI_QUEUED_SLOT) == 2, "the first order goes into the queue");
    CHECK(request(SQUAD_ACT_ART, 6) == 1 && request(54, 0) == 1 && asked_n == 1, "nothing takes its place while it waits");
    CHECK(!request(SQUAD_ACT_OVERDRIVE, 0) && !request(SQUAD_ACT_OVERDRIVE, 80) && !request(SQUAD_ACT_REVIVE, 0), "but Overdrive and a revive go through");
    d->mine = MINE_REVIVE | MINE_OVERDRIVE;
    CHECK(!request(SQUAD_ACT_OVERDRIVE, 0) && request(SQUAD_ACT_OVERDRIVE, 80) && request(SQUAD_ACT_REVIVE, 0), "unless they are the mod's, and the player's command always");
    d->mine = 0;
    ticks(20);
    CHECK(asked_n == 1, "nobody asks meanwhile");
    begins(2), ticks(1);
    CHECK(!d->pend && d->used == 1, "used once it is the current act");
    ticks(10);
    CHECK(asked_n == 2 && seen.recent[0].tag == 3 && seen.recent[0].outcome == SQUAD_USED && seen.recent[0].age_ms > 300, "the next question tells");
    AT(ai, SQUAD_AI_QUEUED) = 54, AT(ai, SQUAD_AI_ACT) = 54, ticks(1);
    CHECK(d->thrown == 1 && !d->pend && AT(ai, SQUAD_AI_QUEUED) == 54, "another act in its place: thrown away, and that one stays");
    ticks(10);
    CHECK(seen.recent[0].outcome == SQUAD_THROWN && seen.recent[1].outcome == SQUAD_USED, "the newest first");

    fresh(), answers(1, ART2, NONE), ticks(10), recast = 0, ticks(1);
    CHECK(!d->pend && d->used == 1, "used once it recharges");
    fresh(), answers(1, ART2, NONE), ticks(10), answers(0, NONE, NONE), ticks(233);   // 4.03 s in the queue
    CHECK(d->thrown == 1 && !AT(ai, SQUAD_AI_QUEUED), "given up after four seconds, and out of the queue");
    fresh(), answers(1, ART2, NONE), ticks(10), ticks(230);
    CHECK(d->pend && !d->thrown, "and not before");

    fresh(), answers(1, ART2, NONE);
    CHECK(request(SQUAD_ACT_ART, 0) == 1 && asked_n == 1 && d->pend && d->slot == 2, "an order takes the place of the game's opening art");
    fresh(), request(SQUAD_ACT_ART, 0), answers(1, ART2, NONE);
    CHECK(request(SQUAD_ACT_ART, 0) == 1 && asked_n == 1, "soon after a question its requests go by the last answer");
    later();
    CHECK(request(SQUAD_ACT_ART, 0) == 1 && asked_n == 2 && d->pend, "and later one asks again");
    ticks(9);
    CHECK(asked_n == 2, "which counts for the battle step too");
    for (int k = 0; k < 2; k++) {
        fresh(), answers(1, ART2, NONE), AT(ai, SQUAD_AI_QUEUED) = k ? SQUAD_ACT_REVIVE : SQUAD_ACT_OVERDRIVE, ticks(20);
        CHECK(!asked_n && AT(ai, SQUAD_AI_QUEUED) == (k ? SQUAD_ACT_REVIVE : SQUAD_ACT_OVERDRIVE), "no order takes the place of the player's Overdrive command or a revive (%d)", k);
        AT(ai, SQUAD_AI_QUEUED) = 0, ticks(1);
        CHECK(asked_n == 1 && d->pend, "asked as soon as it is gone");
    }
    fresh();
    CHECK(request(SQUAD_ACT_ART, 0) == 1 && request(54, 0) == 0 && request(188, 0) == 0 && request(SQUAD_ACT_OVERDRIVE, 80) == 0,
          "no order: arts are held back; moves, revives and Overdrive are the game's");
    take = 0, later();
    CHECK(request(SQUAD_ACT_ART, 0) == 0, "passed: the game's own AI");
    take = 1, later(), request(SQUAD_ACT_ART, 0), take = -1, later();
    CHECK(request(SQUAD_ACT_ART, 0) == 1, "it could not be asked: as at the last answer");
    fresh(), sees = 0;
    CHECK(request(SQUAD_ACT_ART, 0) == 0 && !asked_n, "nothing to choose on: nobody is asked");

    // which order
    fresh(), answers(2, ART2, ART5), barred = 1 << 2, ticks(10);
    CHECK(d->pend && !d->walk && d->slot == 5 && d->tag == 4, "the game objects to the first: the next order");
    fresh(), answers(1, (SquadOrder){.tag = 9, .kind = ORDER_ART, .foe = -1, .slots = 0x2c}, NONE), blocked = 1 << 2, ticks(10);
    CHECK(d->pend && d->slot == 3 && d->tag == 9, "the first slot of an order that can go off");
    fresh(), answers(2, (SquadOrder){.tag = 1, .kind = ORDER_ART, .foe = -1, .slots = 1 << 7}, ART5), tp = 999, ticks(10);
    CHECK(d->slot == 5, "too little TP");
    tp = 1000, begins(5), ticks(11);
    CHECK(d->slot == 7, "just enough");
    fresh(), answers(2, (SquadOrder){.tag = 1, .kind = ORDER_ATTACK, .foe = -1}, ART2), ticks(10);
    CHECK(asked_n == 1 && !d->pend && request(SQUAD_ACT_ART, 0) == 1, "auto-attacks only: the end of the list");
    for (int kind = 0; kind < 256; kind++) {
        if (kind && kind <= ORDER_OVERDRIVE) continue;
        fresh(), answers(2, (SquadOrder){.tag = 1, .kind = (uint8_t)kind, .foe = -1, .slots = 0xff}, ART2), ticks(10);
        CHECK(d->pend && d->slot == 2, "an unknown kind %d is passed over", kind);
    }
    fresh(), answers(2, (SquadOrder){.tag = 1, .kind = ORDER_ART, .foe = 1, .slots = 0xff}, ART2), ticks(10);
    CHECK(d->slot == 0 && d->tag == 1 && AT(actor, 0x138) == 102, "for a foe that is not the target: onto it first");
    fresh(), foe_ok = 0, answers(2, (SquadOrder){.tag = 1, .kind = ORDER_ART, .foe = 1, .slots = 0xff}, ART2), ticks(10);
    CHECK(d->slot == 2 && d->tag == 3 && AT(actor, 0x138) == 101, "one that is down: the next order");
    fresh(), answers(2, (SquadOrder){.tag = 1, .kind = ORDER_ART, .foe = 9, .slots = 0xff}, ART2), ticks(10);
    CHECK(d->slot == 2, "one that isn't there");
    fresh(), answers(1, (SquadOrder){.tag = 1, .kind = ORDER_ART, .foe = 0, .slots = 0xff}, NONE), ticks(10);
    CHECK(d->pend && d->tag == 1, "for the one that is");
    fresh(), answers(1, (SquadOrder){.kind = ORDER_ART, .foe = -1, .slots = 0xff}, NONE), ticks(10);
    CHECK(!d->pend, "an order without a tag");
    fresh(), answers(1, ART2, NONE), answer.n = 255, ticks(10);
    CHECK(d->slot == 2, "more orders than there is room for");

    // who is asked
    fresh(), m.controlled = 1, ticks(40);
    CHECK(!asked_n && !request(SQUAD_ACT_ART, 0), "not the character the player controls");
    fresh(), m.pos = 0, ticks(40);
    CHECK(!asked_n && !request(SQUAD_ACT_ART, 0), "nor whoever has the leader's place");
    fresh(), elsewhere = 1, ticks(40);
    CHECK(!asked_n && !request(SQUAD_ACT_ART, 0), "nor another game's");
    fresh(), m.kind = SQUAD_ON_FOOT + 1, ticks(40);
    CHECK(!asked_n && !request(SQUAD_ACT_ART, 0), "nor one in a Skell");
    fresh(), m.fighting = 0, ticks(40);
    CHECK(!asked_n && !request(SQUAD_ACT_ART, 0), "nor out of a fight");
    fresh(), inside = 1, answers(1, ART2, NONE), ticks(10);
    CHECK(asked_n == 1 && d->slot == 2, "a question within a question is none");

    // Overdrive, revives and what is left to the game
    const SquadOrder enter = {.tag = 6, .kind = ORDER_OVERDRIVE, .foe = -1}, help = {.tag = 7, .kind = ORDER_REVIVE, .foe = -1};
    fresh(), answers(2, enter, ART5), tp = 2999, ticks(10);
    CHECK(d->pend && d->act == SQUAD_ACT_ART && d->tag == 4, "too little TP for Overdrive: the next order");
    fresh(), answers(2, enter, ART5), od_ready = 0, ticks(10);
    CHECK(d->pend && d->act == SQUAD_ACT_ART, "the game doesn't let it: the next order");
    fresh(), answers(2, enter, ART5), ticks(10);
    CHECK(d->pend && AT(ai, SQUAD_AI_QUEUED) == SQUAD_ACT_OVERDRIVE && d->tag == 6, "Overdrive goes into the queue");
    AT(ai, SQUAD_AI_QUEUED) = 0, AT(ai, SQUAD_AI_ACT) = SQUAD_ACT_OVERDRIVE, ticks(1);
    CHECK(!d->pend && d->recent[0].outcome == SQUAD_USED, "used");
    fresh(), answers(2, help, ART5), ticks(10);
    CHECK(d->act == SQUAD_ACT_ART, "nobody to revive");
    fresh(), answers(2, help, ART5), AT(ai, SQUAD_AI_RESCUE) = 0, ticks(10);
    CHECK(AT(ai, SQUAD_AI_QUEUED) == SQUAD_ACT_REVIVE && d->tag == 7, "a revive goes into the queue");
    ticks(20);
    CHECK(d->pend && asked_n == 1, "and waits there as ours");
    static const int mine[][3] = {{0, 0, 0}, {MINE_REVIVE, 1, 0}, {MINE_OVERDRIVE, 0, 1}, {MINE_REVIVE | MINE_OVERDRIVE, 1, 1}};
    for (int i = 0; i < 4; i++) {
        fresh(), answer.mine = (uint8_t)mine[i][0], ticks(10);
        CHECK(request(SQUAD_ACT_REVIVE, 0) == mine[i][1] && request(SQUAD_ACT_OVERDRIVE, 80) == mine[i][2] && !request(SQUAD_ACT_OVERDRIVE, 0) && request(SQUAD_ACT_ART, 0),
              "held back: what the mod says is its own (%d), never the player's command", mine[i][0]);
    }
    fresh(), answers(1, (SquadOrder){.tag = 1, .kind = ORDER_GAME, .foe = -1}, NONE), answer.mine = 3, ticks(10);
    CHECK(!request(SQUAD_ACT_ART, 7) && !request(SQUAD_ACT_REVIVE, 0) && request(SQUAD_ACT_OVERDRIVE, 80), "the game chooses, and revives; Overdrive stays the mod's");
    fresh(), answers(1, (SquadOrder){.tag = 1, .kind = ORDER_GAME_NO_TP, .foe = -1}, NONE), ticks(10);
    CHECK(!request(SQUAD_ACT_ART, 0) && request(SQUAD_ACT_ART, 7), "without the arts that cost TP");
    answers(0, NONE, NONE), ticks(10);
    CHECK(request(SQUAD_ACT_ART, 0), "until the next answer");

    fresh(), answers(1, (SquadOrder){.tag = 1, .kind = ORDER_GAME, .foe = 1, .part = ORDER_PART_BREAK}, NONE), ticks(10);
    CHECK(d->foe == 102 && !request(SQUAD_ACT_ART, 0) && hook->part(m.actor, 5) == 3, "the game's arts, on the foe and the part the mod names");
    CHECK(!squad_choice_drives(m.ai), "and whoever helps the game's own arts goes on");
    fresh(), answers(1, ART2, NONE);
    CHECK(!request(SQUAD_ACT_REVIVE, 0) && asked_n == 1, "the game's first revive of a fight goes through when nobody claims it");
    fresh(), answers(1, ART2, NONE), answer.mine = MINE_REVIVE;
    CHECK(request(SQUAD_ACT_REVIVE, 0), "not when it is the mod's");
    fresh(), answers(2, help, ART5), AT(ai, SQUAD_AI_RESCUE) = 0, AT(ai, SQUAD_AI_ACT) = SQUAD_ACT_REVIVE, ticks(10);
    CHECK(d->act == SQUAD_ACT_ART, "no second revive while one plays out");
    fresh(), answers(1, ART5, NONE), tp = -1, ticks(10);
    CHECK(d->pend, "TP that can't be read stops no art that costs none");

    // a walk: only reach is in the way
    #define STARTS(slot_) (AT(ai, SQUAD_AI_QUEUED) = 0, AT(ai, SQUAD_AI_ACT) = SQUAD_ACT_ART, AT(ai, SQUAD_AI_ACT_SLOT) = (slot_))
    fresh(), objections = SQUAD_OUT_OF_REACH, answers(1, ART2, NONE), ticks(10);
    CHECK(d->pend && d->walk && d->tag == 3, "queued out of reach: the engine walks the member in");
    STARTS(2);
    for (int i = 0; i < 10; i++) away -= 1, ticks(10);
    CHECK(d->pend && d->walk && seen.walk_tag == 3 && asked_n > 5, "asked on the way, and told what it walks for");
    objections = 0, answers(1, ART5, NONE), ticks(10);
    CHECK(d->pend && !d->walk && d->slot == 5, "an order that can act takes the walk's place");
    fresh(), objections = SQUAD_OUT_OF_REACH, answers(1, ART2, NONE), ticks(10);
    STARTS(2), ticks(5), recast = 0, ticks(1);
    CHECK(!d->pend && d->used == 1, "used once the art recharges");
    fresh(), objections = SQUAD_OUT_OF_REACH, answers(1, ART2, NONE), ticks(10);
    STARTS(2), ticks(110);
    CHECK(!d->thrown && d->steer_foe == 101 && reached && d->steer_tag == 3 && seen.steer_tag == 3, "a walk without gain ends, then straight in");
    dropped = 0, ticks(130);
    CHECK(dropped && !d->steer_tag && clock_ns < d->steer_rest_ns, "and that ends too, with a rest");
    fresh(), objections = SQUAD_OUT_OF_REACH | SQUAD_STATE, answers(1, ART2, NONE), ticks(30);
    CHECK(!d->pend && !d->walk, "nobody walks for an art that could not go off there either");

    // out of reach, with an order below it that could act from here
    const SquadOrder below[] = {ART5, {.tag = 4, .kind = ORDER_ATTACK, .foe = 1}, {.tag = 4, .kind = ORDER_ATTACK, .foe = -1}, {.tag = 4, .kind = ORDER_GAME, .foe = -1}, {.tag = 4, .kind = ORDER_HOLD, .foe = 1}};
    for (int i = 0; i < 5; i++) {
        fresh(), blocked = 1 << 2, answers(2, ART2, below[i]), ticks(10);
        CHECK(d->pend && d->walk && d->tag == 3 && AT(actor, 0x138) == 101 && !d->game, "the walk goes before the order below it, %d", i);
        STARTS(2);
        for (int k = 0; k < 6; k++) away -= 1, ticks(10);
        CHECK(d->pend && d->walk && d->tag == 3 && AT(actor, 0x138) == 101 && !turns, "and goes on, %d", i);
        fresh(), blocked = 1 << 2, answers(2, below[i], ART2), ticks(10);
        CHECK(i == 4 ? d->walk && d->tag == 3 : !d->walk, "and after one above it that acts, %d", i);
    }
    fresh(), blocked = 1 << 2, answers(2, ART2, ART5);
    CHECK(request(SQUAD_ACT_ART, 6) == 1 && !d->pend, "the game's own art doesn't slip in before the walk");
    ticks(1);
    CHECK(d->pend && d->walk, "which begins at the next battle step");
    STARTS(2), ticks(110);
    CHECK(!d->pend && reached && d->steer_tag == 3, "a walk that came to nothing: straight in, still before the order below");
    ticks(140);
    CHECK(!d->steer_tag && d->pend && !d->walk && d->tag == 4, "and when that gets nowhere, the order below has its turn");
    begins(5), ticks(1), AT(ai, SQUAD_AI_ACT) = 0, answers(1, ART2, NONE), ticks(520);
    CHECK(d->steer_tag == 3, "until the rest is over");
    fresh(), blocked = 1 << 2, answers(1, (SquadOrder){.tag = 3, .kind = ORDER_ART, .foe = -1, .slots = 0x24}, NONE), ticks(10);
    CHECK(d->pend && !d->walk && d->slot == 5, "of one order's slots, the one that can act from here goes first");
    fresh(), answers(1, below[4], NONE), ticks(10), blocked = 1 << 2, answers(2, ART2, below[4]), ticks(10);
    CHECK(d->walk && d->foe == 102 && d->walk_foe == 102, "a hold below it that stands goes on");
    STARTS(2), ticks(130);
    CHECK(d->steer_tag == 3 && d->foe == 102 && AT(actor, 0x138) == 102, "straight in too");

    // holds
    const SquadOrder stay = {.tag = 2, .kind = ORDER_ATTACK, .foe = 1};
    fresh(), answers(1, stay, NONE), ticks(10);
    CHECK(d->foe == 102 && AT(actor, 0x138) == 102 && hook->retarget(NULL, &m) == 1, "kept on the foe");
    ticks(10);
    CHECK(seen.hold_tag == 2 && seen.hold_foe == 1, "and told");
    AT(actor, 0x138) = 101, ticks(10);
    CHECK(AT(actor, 0x138) == 102, "taken back when the engine moves it");
    AT(ai, SQUAD_AI_ORDERS) = SQUAD_ORDER_FOCUS;
    CHECK(hook->retarget(NULL, &m) == 0 && !d->foe, "a battle command ends it");
    AT(actor, 0x138) = 101, ticks(10);
    CHECK(AT(actor, 0x138) == 101, "and has the target while it stands");
    AT(ai, SQUAD_AI_ORDERS) = 0, ticks(10);
    CHECK(d->foe == 102, "it comes back after the command");
    clock_ns += 60000 * MS;
    CHECK(hook->retarget(NULL, &m) == 1, "a pause doesn't end the hold, whoever asks first after it");
    for (int i = 0; i < 11; i++) clock_ns += 100 * MS, hook->retarget(NULL, &m);
    CHECK(hook->retarget(NULL, &m) == 0, "a hold not renewed for a second ends");
    ticks(10), answers(0, NONE, NONE), ticks(10);
    CHECK(!d->foe, "and so does one whose order is gone");
    answers(1, stay, NONE), ticks(10), foe_ok = 0;
    CHECK(hook->retarget(NULL, &m) == 0, "the foe is down");
    fresh(), answers(2, (SquadOrder){.tag = 5, .kind = ORDER_HOLD, .foe = 1}, ART5), ticks(10);
    CHECK(d->foe == 102 && d->hold_tag == 5 && d->pend && d->tag == 4, "kept on it, and the next order counts too");

    fresh(), answers(1, stay, NONE), foe_flags = FOE_DOWN, AT(actor, 0x138) = 102, ticks(10);
    CHECK(!d->foe, "one that is down is passed over, also as the target");
    fresh(), answers(1, stay, NONE), ticks(10), AT(ai, SQUAD_AI_ORDERS) = 1 << 4, AT(actor, 0x138) = 101, ticks(20);
    CHECK(!d->foe && AT(actor, 0x138) == 101, "any new battle command ends a hold and has the target");
    ticks(60);
    CHECK(d->foe == 102, "for a second: one that lasts all fight (melee arts only) doesn't take the foe from the mod for good");
    AT(ai, SQUAD_AI_ORDERS) = 0, ticks(10), AT(ai, SQUAD_AI_ORDERS) = 1 << 4, ticks(10);
    CHECK(!d->foe, "given again it counts again");
    fresh(), answers(1, stay, NONE), ticks(10), AT(ai, SQUAD_AI_ORDERS) = 1 << 4, ticks(50), AT(ai, SQUAD_AI_ORDERS) = 3 << 4, ticks(30);
    CHECK(!d->foe, "a second command within that second has its own");
    ticks(50);
    CHECK(d->foe == 102, "and no more");
    fresh(), answers(1, stay, NONE), ticks(10), AT(ai, SQUAD_AI_ORDERS) = SQUAD_ORDER_FOCUS, ticks(200), AT(ai, SQUAD_AI_ORDERS) = 1 << 4, ticks(30);
    CHECK(!d->foe, "also one that takes the place of Concentrate fire!");
    ticks(50);
    CHECK(d->foe == 102, "for a second");
    fresh(), answers(1, stay, NONE), ticks(10), AT(ai, SQUAD_AI_ORDERS) = SQUAD_ORDER_FOCUS, AT(actor, 0x138) = 101, ticks(200);
    CHECK(!d->foe && AT(actor, 0x138) == 101, "Concentrate fire! has it for as long as it stands");

    // of several holds the first that stands counts, and nobody is pulled back and forth
    const SquadOrder hold_a = {.tag = 1, .kind = ORDER_HOLD, .foe = 1}, hold_b = {.tag = 2, .kind = ORDER_HOLD, .foe = 0};
    fresh(), answers(3, hold_a, hold_b), answer.order[2] = hold_a, answer.order[2].tag = 3, ticks(10), turns = 0, ticks(100);
    CHECK(d->foe == 102 && d->hold_tag == 1 && !turns, "the first hold, once (%d)", turns);
    foe_flags = FOE_DOWN, ticks(20);
    CHECK(d->foe == 101 && d->hold_tag == 2, "its foe is down: the next one");

    // an order for another foe is judged by what stands in the way there
    const SquadOrder hold1 = {.tag = 5, .kind = ORDER_HOLD, .foe = 1}, b2 = {.tag = 8, .kind = ORDER_ART, .foe = 1, .slots = 1 << 2}, a5 = {.tag = 9, .kind = ORDER_ART, .foe = 0, .slots = 1 << 5};
    fresh(), answers(2, hold1, ART2), far_at[1] = 1 << 2, ticks(10);
    CHECK(d->pend && d->walk && d->walk_foe == 102, "in reach of the first foe, not of the one it is put on: a walk");
    fresh(), answers(2, hold1, ART2), far_at[0] = 1 << 2, ticks(10);
    CHECK(d->pend && !d->walk && d->slot == 2, "and the other way round: used");
    fresh(), answers(1, b2, NONE), recast = 0, ticks(10);
    CHECK(!d->foe && AT(actor, 0x138) == 101, "nobody changes foes for an art that recharges");
    fresh(), answers(1, b2, NONE), ticks(10), begins(2), recast = 0, ticks(20);
    CHECK(d->foe == 102, "but between two uses it stays");
    fresh(), answers(1, b2, NONE), objections = SQUAD_STATE, ticks(10);
    CHECK(!d->foe && AT(actor, 0x138) == 101, "nor for one that can't go off there");
    fresh(), answers(2, a5, b2), answer.order[1].slots = 1 << 6, far_at[0] = 1 << 5, far_at[1] = 1 << 6, ticks(10);
    CHECK(d->walk && d->tag == 9 && d->foe == 101, "both too far: to the first");
    AT(ai, SQUAD_AI_QUEUED) = 0, AT(ai, SQUAD_AI_ACT) = SQUAD_ACT_ART, AT(ai, SQUAD_AI_ACT_SLOT) = 5;
    for (int i = 0; i < 5; i++) away -= 1, ticks(10);
    CHECK(d->walk && d->tag == 9 && d->foe == 101 && d->hold_tag == 9 && AT(actor, 0x138) == 101, "and on the way the second doesn't turn it round");
    CHECK(turns < 10, "nor turns to it at each question: %d times", turns);
    far_at[1] = 0, ticks(10);
    CHECK(d->walk && d->tag == 9 && d->foe == 101, "nor once it could go off");
    answers(2, b2, a5), answer.order[0].slots = 1 << 6, ticks(11);
    CHECK(!d->walk && d->pend && d->tag == 8 && d->foe == 102, "unless it is the one above");

    // an art that waits for its side at another foe: the member stays on that one
    for (int k = 0; k < 5; k++) {   // a hold on the first foe below it and above it, attacks there, the game's arts there, an art there that wants a side too
        const SquadOrder there[] = {{.tag = 5, .kind = ORDER_HOLD, .foe = 0}, {.tag = 5, .kind = ORDER_HOLD, .foe = 0}, {.tag = 5, .kind = ORDER_ATTACK, .foe = 0},
                                    {.tag = 5, .kind = ORDER_GAME, .foe = 0}, {.tag = 5, .kind = ORDER_ART, .foe = 0, .slots = 1 << 3}};
        fresh(), go = 0, answers(2, k == 1 ? there[k] : b2, k == 1 ? b2 : there[k]), ticks(12), turns = 0, ticks(60);
        CHECK(d->foe == 102 && AT(actor, 0x138) == 102 && !turns && place_art == 52, "its own foe goes first while an art waits for its side (%d: %d turns)", k, turns);
        go = 1, ticks(11);
        CHECK(d->pend && d->tag == 8 && d->foe == 102, "then it is used there (%d)", k);
        begins(2), ticks(1), answers(1, there[k], NONE), go = 0, ticks(21);
        CHECK(d->foe == 101, "and with that order gone the other foe counts (%d)", k);
    }
    for (int k = 0; k < 2; k++) {   // too far off as well, the hold below it and above it
        const SquadOrder first = {.tag = 5, .kind = ORDER_HOLD, .foe = 0};
        fresh(), go = 0, far_at[1] = 1 << 2, answers(2, k ? first : b2, k ? b2 : first), ticks(11), turns = 0, ticks(60);
        CHECK(d->foe == 102 && !turns && !d->walk, "also before a walk (%d: %d turns)", k, turns);
    }
    for (int k = 0; k < 2; k++) {   // another act plays out meanwhile
        const SquadOrder first = {.tag = 5, .kind = ORDER_HOLD, .foe = 0};
        fresh(), go = 0, answers(2, k ? first : b2, k ? b2 : first), ticks(12), turns = 0, barred = 1 << 2, ticks(60);
        CHECK(d->foe == 102 && !turns, "nor while something short stands in the art's way (%d: %d turns)", k, turns);
        answers(1, first, NONE), ticks(10);
        CHECK(d->foe == 101, "with that order gone the hold counts at once (%d)", k);
        barred = 0, answers(2, k ? first : b2, k ? b2 : first), ticks(20), foe_flags = FOE_DOWN, ticks(10);
        CHECK(d->foe == 101, "and with its foe down (%d)", k);
        fresh(), go = 0, answers(1, b2, NONE), ticks(20), take = 2, answers(1, first, NONE), ticks(10);
        CHECK(d->foe == 101 && d->hold_tag == 5, "and for the next chooser (%d)", k);
        take = 1;
    }
    fresh(), go = 0, answers(2, (SquadOrder){.tag = 5, .kind = ORDER_ATTACK, .foe = 0}, b2), ticks(30);
    CHECK(d->foe == 101, "attacks above it go first");

    // a hold below an order that acts goes on
    for (int k = 0; k < 3; k++) {
        fresh(), answers(1, hold1, NONE), ticks(10), AT(ai, SQUAD_AI_RESCUE) = 0;
        answers(2, k == 2 ? enter : k ? help : ART5, hold1), ticks(10);
        CHECK(d->pend && d->foe == 102 && d->hold_tag == 5 && hook->retarget(NULL, &m), "a hold below an order that acts goes on (%d)", k);
    }
    fresh(), answers(1, b2, NONE), ticks(10), begins(2), ticks(1), answers(2, ART5, hold1), ticks(10);
    CHECK(d->pend && d->slot == 5 && d->foe == 102 && d->hold_tag == 5, "also when an order with another tag had the member there");
    fresh(), answers(1, hold1, NONE), ticks(10), answers(3, ART5, (SquadOrder){.tag = 1, .kind = ORDER_ATTACK, .foe = -1}), answer.order[2] = hold1, ticks(10);
    CHECK(d->pend && !d->foe, "but not past one that ends the list");
    for (int k = 0; k < 2; k++) {
        fresh(), answers(1, hold1, NONE), ticks(10), answers(2, (SquadOrder){.tag = 1, .kind = k ? ORDER_GAME : ORDER_ATTACK, .foe = -1}, hold1), ticks(10);
        CHECK(!d->foe, "not below one that ends the list (%d)", k);
    }

    // a revive and Overdrive don't look at the foe
    for (int k = 0; k < 6; k++) {
        SquadOrder o = k % 2 ? enter : help;
        o.foe = (int8_t)(k < 2 ? 1 : k < 4 ? 9 : -5);
        fresh(), foe_flags = FOE_DOWN, AT(ai, SQUAD_AI_RESCUE) = 0, answers(1, o, NONE), ticks(10);
        CHECK(d->pend && d->act == (k % 2 ? SQUAD_ACT_OVERDRIVE : SQUAD_ACT_REVIVE) && !turns, "a revive or Overdrive goes whatever foe says (%d)", k);
    }

    // as many foes as a question names, and nothing to do at any
    fresh(), foe_n = SQUAD_FOES, barred = 0xff, memset(&answer, 0, sizeof answer), answer.n = SQUAD_FOES;
    for (int i = 0; i < SQUAD_FOES; i++) answer.order[i] = (SquadOrder){.tag = (uint8_t)(1 + i), .kind = ORDER_ART, .foe = (int8_t)i, .slots = 1 << 5};
    ticks(30);
    CHECK(turns == 2 * (SQUAD_FOES - 1), "each foe is looked at once in half a second: %d turns", turns);

    static const SquadOrder ENDS[] = {{.tag = 1, .kind = ORDER_GAME, .foe = -1}, {.tag = 1, .kind = ORDER_ATTACK, .foe = -1}, {.tag = 1, .kind = ORDER_GAME_NO_TP, .foe = -1}};
    for (int k = 0; k < 3; k++) {
        fresh(), answers(2, b2, ENDS[k]), far_at[1] = 1 << 2, ticks(10);
        CHECK(d->walk && d->foe == 102 && d->walk_foe == 102, "an art too far off at another foe: there, before an order below it (%d)", k);
        STARTS(2), ticks(260);
        CHECK(!d->walk && !d->steer_tag && !d->foe, "and when that came to nothing, the order below counts (%d)", k);
    }
    fresh(), answers(1, (SquadOrder){.tag = 9, .kind = ORDER_ART, .foe = 0, .slots = 1 << 5}, NONE), objections = SQUAD_STATE, ticks(10);
    CHECK(!d->foe, "nor is it kept on its own target for one that can't go off");
    fresh(), answers(2, a5, b2), far_at[0] = 1 << 5, go = 0, ticks(10);
    CHECK(d->walk && d->tag == 9 && !place_art && AT(actor, 0x138) == 101, "too far off for the first, on the wrong side of the second: nobody goes round that");
    fresh(), answers(1, b2, NONE), far_at[1] = 1 << 2, go = 0, ticks(10);
    CHECK(!d->walk && place_art == 52 && d->foe == 102, "alone it goes to its side first");
    for (int k = 0; k < 2; k++) {
        fresh(), answers(2, k ? hold1 : a5, k ? a5 : hold1), far_at[0] = 1 << 5, ticks(10);
        AT(ai, SQUAD_AI_QUEUED) = 0, AT(ai, SQUAD_AI_ACT) = SQUAD_ACT_ART, AT(ai, SQUAD_AI_ACT_SLOT) = 5, turns = 0;
        for (int i = 0; i < 6; i++) away -= 1, ticks(10);
        CHECK(d->walk && d->walk_foe == 101 && AT(actor, 0x138) == 101 && !turns, "a hold on another foe leaves an art's walk alone (%d)", k);
        answers(1, hold1, NONE), ticks(11);
        CHECK(!d->walk && d->foe == 102, "until that order is gone (%d)", k);
    }
    fresh(), answers(1, (SquadOrder){.tag = 3, .kind = ORDER_STAND, .foe = 1, .slots = 1 << 2}, NONE), ticks(10);
    CHECK(!place_art && AT(actor, 0x138) == 101, "no side of a foe that isn't the target");

    // what ends a walk
    for (int k = 0; k < 2; k++) {   // the game's script picks another target, through the hook: the foe is down, or the player's command
        fresh(), objections = SQUAD_OUT_OF_REACH, answers(1, b2, NONE), ticks(10);
        AT(ai, SQUAD_AI_QUEUED) = 0, AT(ai, SQUAD_AI_ACT) = SQUAD_ACT_ART, AT(ai, SQUAD_AI_ACT_SLOT) = 2, ticks(3);
        if (k) AT(ai, SQUAD_AI_ORDERS) = SQUAD_ORDER_FOCUS; else foe_ok = 0;
        CHECK(d->walk && !hook->retarget(NULL, &m), "the hold is over (%d)", k);
        AT(actor, 0x138) = 101, ticks(1);
        CHECK(!d->walk && !d->pend, "and the walk doesn't go on to the next foe (%d)", k);
    }
    fresh(), answers(1, stay, NONE), ticks(10), AT(ai, SQUAD_AI_ORDERS) = 1 << 4, ticks(10), answers(0, NONE, NONE), AT(ai, SQUAD_AI_ORDERS) = 0, ticks(60);
    AT(ai, SQUAD_AI_ORDERS) = 1 << 3, ticks(10), answers(1, stay, NONE), ticks(10);
    CHECK(d->foe == 102, "a standing order from before a hold doesn't end it, also after a command did once");
    for (int k = 0; k < 4; k++) {   // its order is gone: nothing to do, another art, another foe; or the same with another tag
        const SquadOrder next[] = {NONE, {.tag = 3, .kind = ORDER_ART, .foe = -1, .slots = 1 << 6}, {.tag = 3, .kind = ORDER_ART, .foe = 1, .slots = 1 << 2}, {.tag = 8, .kind = ORDER_ART, .foe = -1, .slots = 1 << 2}};
        fresh(), objections = SQUAD_OUT_OF_REACH, answers(1, ART2, NONE), ticks(10);
        const uint64_t began = d->pend_ns;
        CHECK(d->walk && !d->bound, "walks to its own target (%d)", k);
        barred = 1 << 6, foe_flags = FOE_DOWN, answers(k > 0, next[k], NONE), ticks(11);
        CHECK(k == 3 ? d->walk && d->pend_ns == began : !d->walk && !d->pend && !AT(ai, SQUAD_AI_QUEUED), "and only as long as an order asks for it (%d)", k);
    }
    #define WALKS() (fresh(), objections = SQUAD_OUT_OF_REACH, answers(1, ART2, NONE), ticks(10), STARTS(2), ticks(5))
    WALKS(), away = 3, ticks(1), away = 30, AT(actor, 0x138) = 102, ticks(60);
    CHECK(d->walk && d->walk_foe == 102 && !d->steer_foe, "another target: its gain counts from there");
    fresh(), objections = SQUAD_OUT_OF_REACH, answers(1, b2, NONE), ticks(10), STARTS(2), ticks(1), foe_ok = 0, AT(actor, 0x138) = 101, ticks(1);
    CHECK(!d->walk && !d->pend && !d->steer_foe, "the foe it was for is gone");
    WALKS(), AT(ai, SQUAD_AI_ACT) = SQUAD_ACT_OVERDRIVE, ticks(1);
    CHECK(!d->walk && !d->steer_foe && !d->walk_rest_ns, "another act in its place is no walk that failed");
    WALKS(), AT(ai, SQUAD_AI_ACT) = 54, ticks(1);
    CHECK(!d->walk && d->steer_foe == 101, "the engine gave up: straight in next");
    fresh(), blocked = 1 << 2, answers(2, ART2, (SquadOrder){.tag = 4, .kind = ORDER_ATTACK, .foe = -1}), ticks(10), STARTS(2);
    for (int i = 0; i < 12; i++) AT(actor, 0x138) = 101 + (uint32_t)i % 2, ticks(60);
    CHECK(!d->walk, "a target that keeps changing doesn't make a walk endless");
    fresh(), blocked = 1 << 2, answers(2, ART2, (SquadOrder){.tag = 4, .kind = ORDER_ATTACK, .foe = -1}), ticks(10);
    for (int i = 0; i < 12; i++) AT(actor, 0x138) = 101 + (uint32_t)i % 2, ticks(60);
    CHECK(!d->walk, "nor when it never began");
    fresh(), far_at[1] = 1 << 2, answers(2, b2, ART5), ticks(10), STARTS(2), ticks(2), foe_flags = FOE_DOWN, ticks(10);
    CHECK(!d->walk && d->pend && d->slot == 5, "a named foe that is down: the walk is over at the next question");
    WALKS(), d->steer_foe = 102, d->steer_rest_ns = clock_ns + 60000 * MS, AT(ai, SQUAD_AI_ACT) = 54, ticks(1);
    CHECK(d->steer_foe == 101 && clock_ns > d->steer_rest_ns, "the rest for one foe is not the next one's");
    WALKS(), ticks(2), AT(ai, SQUAD_AI_QUEUED) = SQUAD_ACT_ART, AT(ai, SQUAD_AI_QUEUED_SLOT) = 2, recast = 0, ticks(1);
    CHECK(!d->pend && !AT(ai, SQUAD_AI_QUEUED), "used: the same art doesn't wait a second time");
    WALKS(), ticks(110), dropped = 0, objections = 0, go = 0, place_art = 0, ticks(11);
    CHECK(!d->steer_tag && place_art == 52 && !dropped, "straight in ends as the art waits for its side: that way isn't dropped");
    WALKS(), ticks(110), dropped = 0, place_art = 0, answers(1, (SquadOrder){.tag = 6, .kind = ORDER_STAND, .foe = -1, .slots = 1 << 2}, NONE), ticks(11);
    CHECK(!d->steer_tag && place_ahead && !dropped, "nor the way there ahead of time");
    for (int k = 0; k < 2; k++) {
        fresh(), objections = SQUAD_OUT_OF_REACH, answers(1, ART2, NONE), ticks(10);
        answers(1, (SquadOrder){.tag = 1, .kind = k ? ORDER_GAME : ORDER_ATTACK, .foe = -1}, NONE), ticks(11);
        CHECK(!d->walk && !d->pend && !AT(ai, SQUAD_AI_QUEUED), "attacks only, or the game chooses: the walk is over (%d)", k);
    }
    WALKS(), d->steer_foe = 101, d->cmd_wait = 1, m.fighting = 0, ticks(1);
    CHECK(!d->walk && !d->pend && !d->steer_foe && !d->cmd_wait && !d->fighting && d->recent[0].tag == 3, "nothing but what became of the orders outlasts a fight");
    WALKS(), ticks(110);
    for (int i = 0; i < 13; i++) answer.order[0].tag = (uint8_t)(1 + i % 2), ticks(10);
    CHECK(!d->steer_tag && clock_ns < d->steer_rest_ns, "straight in has its limit whatever the tags");

    // another place in the party
    fresh(), take = 0, ticks(10), m.pos = 2, ticks(1);
    CHECK(!drives[1].ai && drives[2].ai == m.ai, "the place it had is empty");
    ticks(12);
    CHECK(!squad_choice_drives(m.ai), "and passed counts");

    // sides (slot 2: from behind, slot 3: from its side); how long and where to is squad_position.c's
    fresh(), answers(2, ART2, ART5), answer.uses = 1 << 2, go = 0, ticks(10);
    CHECK(d->pend && d->slot == 5 && rounds == 1 && sides == SLOT_BACK && place_art == 52 && !place_ahead, "the art waits for its side, the next order goes first");
    fresh(), answers(1, ART2, NONE), answer.uses = 1 << 2 | 1 << 3 | 1 << 5, go = 0, ticks(100);
    CHECK(!d->pend && rounds >= 10 && sides == (SLOT_BACK | SLOT_SIDE), "on the way nothing is queued; a member with both kinds says so");
    go = 1, ticks(10);
    CHECK(d->pend && place_queued == 52, "there: used, and told");
    ticks(1);
    CHECK(place_kept == 52 && !place_walks && !place_used, "and it keeps to that side while the art waits");
    recast = 0, ticks(1);
    CHECK(!d->pend && place_used == 52, "told as it goes off, too");
    fresh(), answers(1, ART2, NONE), ticks(10), ticks(250);
    CHECK(d->thrown && place_queued == 52 && !place_used, "given up in the queue: not used");
    fresh(), recast = 0, answers(1, (SquadOrder){.tag = 3, .kind = ORDER_STAND, .foe = -1, .slots = 1 << 3}, NONE), ticks(10);
    CHECK(!d->pend && place_art == 53 && place_ahead == 1, "ahead of time while it recharges");
    fresh(), objections = SQUAD_OUT_OF_REACH, answers(1, ART2, NONE), go = 0, ticks(10);
    CHECK(!d->pend && place_art == 52, "out of reach: to its side before the walk");
    go = 1, ticks(11);
    CHECK(d->pend && d->walk && place_queued == 52 && place_kept == 52 && place_walks, "then in from there, on that side all the way");
    CHECK(squad_choice_drives(m.ai) == 2 && !squad_choice_drives(m.ai + 8), "its arts are the chooser's");
    fresh(), answers(1, (SquadOrder){.tag = 1, .kind = ORDER_GAME, .foe = -1}, NONE), ticks(12), clock_ns += 60000 * MS, hook->tick(NULL, &m);
    CHECK(squad_choice_drives(m.ai) == 1, "after a pause it is asked again first: known to be the chooser's it is not");
    fresh(), take = 0, ticks(5);
    CHECK(squad_choice_drives(m.ai) == 1, "not asked yet: nobody else holds its arts");
    ticks(6);
    CHECK(!squad_choice_drives(m.ai), "passed: the game's own AI, and whoever helps that");

    // the part hits land on
    const uint64_t me = m.actor;
    fresh(), ticks(10);
    CHECK(hook->part(me, 5) == 5, "the game's choice");
    answer.part = ORDER_PART_BODY, ticks(10);
    CHECK(hook->part(me, 5) == 0 && hook->part(me + 8, 5) == 5, "the body, for that member only");
    answers(1, (SquadOrder){.tag = 3, .kind = ORDER_ART, .foe = -1, .slots = 1 << 5, .part = ORDER_PART_BREAK}, NONE), answer.part = ORDER_PART_BODY, ticks(10);
    CHECK(d->pend && hook->part(me, 5) == 3, "an order's own part goes first");
    clock_ns += 2100 * MS;
    CHECK(hook->part(me, 5) == 5, "two seconds without an answer: the game's again");
    fresh(), answer.part = ORDER_PART_BREAK, ticks(10), AT(actor, 0x138) = 102;
    CHECK(hook->part(me, 5) == 5, "a part's number is for the foe it was read from");
    fresh(), answers(1, (SquadOrder){.tag = 3, .kind = ORDER_ART, .foe = -1, .slots = 1 << 5, .part = ORDER_PART_BREAK}, NONE), ticks(10), ticks(180);
    CHECK(d->pend && hook->part(me, 5) == 3, "as long as the art waits");
    break_part = 0, ticks(12);
    CHECK(hook->part(me, 5) == 5, "or until the part is gone");
    fresh(), break_part = 0, answer.part = ORDER_PART_BREAK, ticks(10);
    CHECK(hook->part(me, 5) == 5, "nothing left to break");
    fresh(), answers(1, (SquadOrder){.tag = 3, .kind = ORDER_ART, .foe = -1, .slots = 0x24, .part = ORDER_PART_BREAK}, NONE), objections = SQUAD_OUT_OF_REACH, ticks(20);
    CHECK(d->walk && d->slot == 2 && hook->part(me, 5) == 3, "on the way in too");

    // another chooser takes over: it is not shown the tags of the one before
    fresh(), answers(1, ART2, NONE), ticks(10), begins(2), ticks(1), take = 2, answers(1, ART5, NONE), ticks(10);
    CHECK(d->pend && d->slot == 5 && !seen.recent[0].tag, "its order counts at once, and it is shown an empty list");
    begins(5), ticks(1), take = 1, answers(0, NONE, NONE), ticks(10);
    CHECK(seen.recent[0].tag == 3 && !seen.recent[1].tag, "the first one again: its own order only");

    fresh(), answers(1, stay, NONE), ticks(10);
    CHECK(d->foe == 102, "held for the first one");
    take = -1, answers(0, NONE, NONE), ticks(10);
    CHECK(d->foe == 102 && !seen.hold_tag, "not asked just now: all stays");
    take = 2, answers(1, ART5, NONE), ticks(10);
    CHECK(!d->foe && !seen.hold_tag && d->pend && d->slot == 5, "another one: what the first held is let go, and not shown to it");
    fresh(), objections = SQUAD_OUT_OF_REACH, answers(1, ART2, NONE), ticks(10), take = 2, answers(0, NONE, NONE), ticks(10);
    CHECK(!d->pend && !d->walk && !AT(ai, SQUAD_AI_QUEUED), "nor does the first one's walk go on");

    // what must be 0 is 0
    SquadOrder odd = ART5;
    odd.zero[0] = 1, fresh(), answers(2, odd, ART2), ticks(10);
    CHECK(d->pend && d->slot == 2, "an order with something in zero is passed over");
    odd = ART5, odd.foe = -2, fresh(), answers(2, odd, ART2), ticks(10);
    CHECK(d->pend && d->slot == 2, "and one for foe -2");
    fresh(), answers(1, ART2, NONE), answer.zero[2] = 1, logged = 0, ticks(10);
    CHECK(!d->pend && !request(SQUAD_ACT_ART, 0) && logged, "an answer with something there is a pass, and said");

    fresh(), answers(1, ART2, NONE), answer.mine = 4, ticks(10);
    CHECK(!d->pend && !request(SQUAD_ACT_ART, 0), "as is one that claims what this game doesn't know");
    odd = ART5, odd.part = 3, fresh(), answers(2, odd, ART2), ticks(10);
    CHECK(d->pend && d->slot == 2, "an order for a part it doesn't know is passed over");

    // a pause
    fresh(), answers(1, ART2, NONE), ticks(10), clock_ns += 60000 * MS, ticks(1);
    CHECK(d->pend && !d->thrown, "an art that waits does so in battle time");
    // the same member's next fight, or the battle after a pause, begins with a request: the time between is no time to wait either
    for (int k = 0; k < 2; k++) {
        fresh(), ticks(10);
        if (!k) m.fighting = 0, ticks(1);
        clock_ns += 120000 * MS, m.fighting = 1, asked_n = 0;
        CHECK(request(SQUAD_ACT_ART, 0) == 1 && asked_n == 1, "asked at the request (%d)", k);
        answers(1, ART2, NONE), ticks(10);
        CHECK(asked_n == 2 && d->pend, "and %d times in all a moment later (%d)", asked_n, k);
        fresh(), ticks(10);
        if (!k) m.fighting = 0, ticks(1);
        clock_ns += 120000 * MS, m.fighting = 1, answers(1, ART2, NONE);
        CHECK(request(SQUAD_ACT_ART, 0) == 1 && d->pend, "an order at the request (%d)", k);
        ticks(3);
        CHECK(d->pend && !d->thrown && AT(ai, SQUAD_AI_QUEUED) == SQUAD_ACT_ART, "still waits a moment later (%d)", k);
    }
    // the slot of the art that is still the current act again, and a revive takes the queue
    fresh(), answers(1, ART2, NONE), ticks(10), begins(2), ticks(1);
    CHECK(d->used == 1, "used");
    ticks(10), AT(ai, SQUAD_AI_QUEUED) = SQUAD_ACT_REVIVE, ticks(1);
    CHECK(d->used == 1 && d->thrown == 1, "a second one that never began: %d used, %d thrown", d->used, d->thrown);
    // the fight can't be read for once: the game's own arts, not the answer before
    fresh(), ticks(10);
    CHECK(request(SQUAD_ACT_ART, 0) == 1, "held back");
    sees = 0, ticks(10);
    CHECK(request(SQUAD_ACT_ART, 0) == 0, "still held back with nothing to choose on");
    // nobody could be asked at the start of a fight: not at each request again
    fresh(), take = -1, request(SQUAD_ACT_ART, 0), request(SQUAD_ACT_ART, 0);
    CHECK(asked_n == 1, "asked %d times", asked_n);

    the_players_own();

    // the end
    fresh(), answers(1, stay, NONE), ticks(10);
    squad_choose(NULL, CHOOSE_SQUAD | CHOOSE_PLAYER);
    CHECK(hook->retarget(NULL, &m) == 0, "its holds end at once");
    CHECK(active, "off at the next step, not on another thread");
    ticks(1);
    CHECK(!active && !d->ai, "off, and nothing is kept");
    CHECK(!request(SQUAD_ACT_ART, 0), "all is the game's");
    printf("squad_exec_check: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
