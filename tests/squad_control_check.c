// runtime/squad_control.c and pad_step.c without the game: the game's objects are plain memory here and its calls are stubs. When the AI of the
// character the player controls is let go and held again, on each way out; what the stick, A and R do meanwhile; and when MINUS counts as held.
// Built and run by tests/squad_exec_test.py.
#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
static uint8_t image[0x1f90600 + 0x40] __attribute__((aligned(16)));
#define MAIN ((uint64_t)(uintptr_t)image)
#include "../runtime/squad_control.c"
#include "../runtime/pad_step.c"

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define AT(p, off) (*(uint32_t *)((p) + (off)))
#define PTR(p, off, to) (*(uint64_t *)((p) + (off)) = (uint64_t)(uintptr_t)(to))

static uint8_t ai[0x400] __attribute__((aligned(16))), actor[0x400] __attribute__((aligned(16))), holder[0x1400] __attribute__((aligned(16))),
    arts[0x5200] __attribute__((aligned(16))), foes[2][0x400] __attribute__((aligned(16))), slots[0x20] __attribute__((aligned(16))), hint[0x200] __attribute__((aligned(16)));
static uint8_t action[0x40] __attribute__((aligned(16)));
static uint64_t clock_ns = 1000000000000ull;
static uint32_t objections, listened, minus;
static int32_t stick;
static int not_fighting, none_to_pick;
static int holds, releases, cancels, can_use = 1, used_slot = -1, queued_n, foe_down, in_an_art, nexts, prevs, next_refuses;
static Cpu cpu;
static SquadMember m;

uint64_t kern_now_ns(void) { return clock_ns; }
void rt_log(const char *fmt, ...) { (void)fmt; }
void *mem_kernel_alloc(uint64_t n, uint64_t align) { static uint8_t room[64] __attribute__((aligned(16))); (void)n, (void)align; return room; }
void input_game_stick(int32_t *lx, int32_t *ly) { *lx = stick, *ly = 0; }
int mod_events_listened(uint32_t kind) { return kind == MOD_EV_MINUS_HELD && listened; }
void mod_event_fire(uint32_t kind, const uint32_t *a, int n) { (void)a, (void)n, minus += kind == MOD_EV_MINUS_HELD; }
uint64_t squad_ai_actor(uint32_t h) { return h == 101 || h == 102 ? (uint64_t)(uintptr_t)foes[h - 101] : h == 7 ? (uint64_t)(uintptr_t)actor : 0; }
static int went_off;
void squad_position_used(uint64_t a, int art) { CHECK(a == (uint64_t)(uintptr_t)ai, "another's"); went_off = art; }
static uint64_t controlled;
uint64_t squad_ai_controlled(void) { return controlled; }
int squad_ai_fighting(uint64_t a) { return a == (uint64_t)(uintptr_t)actor ? m.fighting : !not_fighting; }
int squad_ai_down(Cpu *c, uint64_t a) { (void)c; return foe_down && a == (uint64_t)(uintptr_t)foes[1]; }
static uint32_t far_slots;
void squad_ai_palette(Cpu *c, uint64_t a, int art[SQUAD_SLOTS], uint32_t no[SQUAD_SLOTS]) {
    (void)c, (void)a;
    for (int i = 0; i < SQUAD_SLOTS; i++) art[i] = 50 + i, no[i] = objections | (far_slots >> i & 1 ? SQUAD_OUT_OF_REACH : 0);
}
void squad_ai_queue(Cpu *c, uint64_t a, int act, uint32_t a2, uint32_t a3, uint32_t a4) { (void)c, (void)a, (void)a3, (void)a4; CHECK(squad_control_queues(), "a request of ours that our own hook would hold back"); queued_n++, AT(ai, SQUAD_AI_QUEUED) = (uint32_t)act, AT(ai, SQUAD_AI_QUEUED_SLOT) = a2; }
float squad_view_distance(uint64_t a, uint64_t b) { (void)a, (void)b; return 5; }
static void art_begins(int slot) { AT(arts, 0x4c + 0x130 * slot) = 0, AT(arts, 0x512c) = (uint32_t)slot, arts[0x64 + 0x130 * slot] = 0; }
uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    va_list v;
    uint64_t a[3] = {0};
    va_start(v, n);
    for (int i = 0; i < n && i < 3; i++) a[i] = va_arg(v, uint64_t);
    va_end(v);
    memset(c->x, 0xee, 8 * 19);   // the game's own use of them
    switch (fn - MAIN) {
    case AI_MSG: {
        const uint32_t *w = (const uint32_t *)(uintptr_t)a[1];
        CHECK(w[1] == 7 && w[2] == 1, "a message to their AI");
        if (w[3] == MSG_HOLD) holds++, AT(ai, 0x150)++, AT(ai, SQUAD_AI_ACT) = 0;   // it ends the act under way
        else if (w[3] == MSG_RELEASE_BATTLE) releases++, AT(ai, 0x150) = 0;
        else CHECK(0, "message %u", w[3]);
        return 0;
    }
    case ACTION_FLAG: CHECK(a[0] == (uint64_t)(uintptr_t)action && a[1] == FLAG_ART, "the action's flag"); return (uint64_t)in_an_art | 0xab00;   // (a bool: the rest is noise)
    case NEXT_TARGET:
    case PREV_TARGET:
        CHECK(a[0] == (uint64_t)(uintptr_t)actor && !in_an_art, "the next target"); nexts++, prevs += fn - MAIN == PREV_TARGET;
        if (!next_refuses && !none_to_pick) AT(actor, 0x138) = 102;
        return (uint64_t)!next_refuses;
    case PALETTE_STATE: return (uint64_t)(uintptr_t)slots;
    case CAN_USE: {   // nor while an art runs, nor out of reach
        const uint32_t r = AT(arts, 0x512c), at = AT(slots, 0xc);
        const int ok = can_use && (r > 40 || arts[0x64 + 0x130 * r]) && !(far_slots >> at & 1) && !(objections & SQUAD_OUT_OF_REACH);
        if (!ok) hint[0x1c4] = 1;
        return (uint64_t)ok;
    }
    case USE_ART: CHECK(AT(slots, 0xc) == a[1], "the cursor is on the slot"); used_slot = (int)a[1], art_begins(used_slot); return 1;
    }
    CHECK(0, "a call to %llx", (unsigned long long)(fn - MAIN));
    return 0;
}

static void cancel(void) { cancels++; }
static int who = 5, game;
static uint32_t buttons, why;
static void frame_(int n) {   // n frames: the pad's step, then the battle step
    while (n--) {
        clock_ns += 16 * MS;
        for (int i = 0; i < 31; i++) cpu.x[i] = (uint64_t)i;
        uint32_t b = buttons;
        cpu.x[2] = (uint64_t)(uintptr_t)&b, cpu.x[3] = why;
        rt_pad_step(&cpu);
        CHECK(cpu.x[30] == 30 && cpu.x[1] == 1, "the pad step's registers");
        squad_control_step(&cpu, &m, who, game, cancel);
    }
}
static void pad_(int n, uint32_t b, uint32_t reasons) {   // the pad's step alone
    while (n--) clock_ns += 16 * MS, cpu.x[2] = (uint64_t)(uintptr_t)&b, cpu.x[3] = reasons, rt_pad_step(&cpu);
}
static void menu_(int n, uint32_t b) { pad_(n, b, 4); }   // the battle stands still
static void ai_acts(int slot) { AT(ai, SQUAD_AI_ACT) = SQUAD_ACT_ART, AT(ai, SQUAD_AI_ACT_SLOT) = (uint32_t)slot; }
static void press(uint32_t b) { buttons = b, frame_(1), buttons = 0; }
static void charge(void) { for (int i = 0; i < 8; i++) AT(arts, 0x4c + 0x130 * i) = 1; AT(arts, 0x512c) = (uint32_t)-1; }
static void fresh(void) {
    squad_control_end(&cpu, "test");
    memset(ai, 0, sizeof ai), memset(actor, 0, sizeof actor), memset(arts, 0, sizeof arts), memset(foes, 0, sizeof foes), memset(slots, 0, sizeof slots);
    AT(ai, 8) = AT(actor, 0x130) = 7, AT(ai, 0x150) = 1, AT(actor, 0x2c0) = 1, AT(actor, 0x138) = 101;
    foes[0][0xb4] = foes[1][0xb4] = 5;
    PTR(actor, 0x1e0, holder), PTR(holder, 0x12b8, arts), PTR(image, HINTS, hint), PTR(actor, 0x1f8, action), PTR(action, 0x20, action);
    PTR(image, AI_MGR + 0x18 + 16, ai), image[AI_MGR + 0x21] = 1, image[AI_MGR + 0x18 + 16 + 9] = 0;
    for (int i = 0; i < 8; i++) AT(arts, 0x38 + 0x130 * i) = 50 + (uint32_t)i;
    charge();
    m = (SquadMember){.ai = (uint64_t)(uintptr_t)ai, .actor = (uint64_t)(uintptr_t)actor, .kind = SQUAD_ON_FOOT, .fighting = 1, .controlled = 1};
    controlled = m.actor, who = 5, game = 0, stick = 0, buttons = why = objections = 0, can_use = 1, used_slot = -1, foe_down = 0, hint[0x1c4] = 0;
    holds = releases = cancels = queued_n = in_an_art = nexts = prevs = next_refuses = not_fighting = none_to_pick = 0, far_slots = 0, went_off = 0;
}

int main(void) {
    squad_control_trace(1);
    // letting go, and each way back
    fresh(), who = 0, frame_(20);
    CHECK(!releases && !squad_control_running() && squad_control_route() == CONTROL_WAIT, "nobody wants them");
    who = 5, AT(actor, 0x2c0) = 0, frame_(20);
    CHECK(!releases, "not with the weapon away: the AI would leave the fight");
    AT(ai, SQUAD_AI_QUEUED) = SQUAD_ACT_ART, AT(actor, 0x2c0) = 1, frame_(1);
    CHECK(releases == 1 && !AT(ai, 0x150) && squad_control_route() == CONTROL_AI && !AT(ai, SQUAD_AI_QUEUED), "let go, without the art its script asked for before");
    frame_(50);
    CHECK(releases == 1 && !holds, "once");
    for (int way = 0; way < 7; way++) {
        fresh(), frame_(3);
        CHECK(squad_control_running() && releases == 1, "way %d: on", way);
        SquadMember other = m;
        switch (way) {
        case 0: who = 0; break;
        case 1: m.fighting = 0; break;
        case 2: AT(actor, 0x2c0) = 0; break;
        case 3: squad_control_end(&cpu, "a fault"), who = 0; break;
        case 4: m.fighting = 0, buttons = 0, cpu.x[2] = (uint64_t)(uintptr_t)&buttons, cpu.x[3] = 0, rt_pad_step(&cpu); break;   // the battle steps have stopped
        case 5: controlled = 0, cpu.x[2] = (uint64_t)(uintptr_t)&buttons, rt_pad_step(&cpu); break;   // into a Skell
        case 6: image[AI_MGR + 0x21] = 0, who = 0; break;   // their AI object is gone
        }
        if (way < 3 || way == 6) frame_(1);
        CHECK(!squad_control_running() && holds == (way != 6) && AT(ai, 0x150) == (way != 6) && squad_control_route() == CONTROL_WAIT && !squad_control_foe(), "way %d: held again, once (%d)", way, holds);
        m = other;
    }

    // the stick
    fresh(), frame_(3), stick = 20000, frame_(1);
    CHECK(holds == 1 && cancels == 1 && squad_control_route() == CONTROL_PALETTE, "the stick takes the controls, and what waited is taken back");
    CHECK(squad_control_fire(&cpu, 3) == 1 && used_slot == 3 && !AT(slots, 0xc), "an order goes through the palette, the cursor stays");
    frame_(5);
    CHECK(squad_control_route() == CONTROL_PALETTE, "that art was no press of the player's");
    can_use = 0;
    CHECK(!squad_control_fire(&cpu, 4) && !hint[0x1c4], "refused, and no hint for a press nobody made");
    AT(ai, SQUAD_AI_QUEUED) = ACT_WALK, frame_(1);
    CHECK(AT(ai, SQUAD_AI_QUEUED) == ACT_WALK, "a walk in the queue stays");
    game = 1, frame_(1);
    CHECK(!AT(ai, SQUAD_AI_QUEUED), "unless the game's AI is to choose");
    stick = 0, frame_(20);
    CHECK(holds == 1 && releases == 1, "0.32 s after the stick");
    frame_(10);
    CHECK(releases == 2 && squad_control_route() == CONTROL_AI, "and back after 0.4 s");
    who = 0, stick = 20000, frame_(1);
    CHECK(holds == 2 && !squad_control_running(), "off with the stick held: held once more only");

    fresh(), stick = 20000, AT(ai, SQUAD_AI_QUEUED) = SQUAD_ACT_ART, frame_(10);
    CHECK(squad_control_running() && !releases && !holds && squad_control_route() == CONTROL_PALETTE && !AT(ai, SQUAD_AI_QUEUED), "begun while the player steers: the AI isn't let go for a step (%d)", releases);
    who = 0, frame_(1);
    CHECK(!holds && AT(ai, 0x150) == 1, "nor held twice");
    fresh(), stick = 20000, frame_(10), stick = 0, frame_(30);
    CHECK(releases == 1 && squad_control_route() == CONTROL_AI, "let go after the stick");

    // what a held AI asked for would sit in its queue, and it asks for nothing more
    fresh(), frame_(3), game = 1, AT(ai, SQUAD_AI_QUEUED) = SQUAD_ACT_ART, stick = 20000, frame_(1);
    CHECK(squad_control_route() == CONTROL_PALETTE && !AT(ai, SQUAD_AI_QUEUED), "an art the AI had just asked for doesn't wait there while the player steers");
    CHECK(!squad_control_keeps(SQUAD_ACT_ART), "steered: its next one is asked for, and goes through the palette");
    fresh(), frame_(3), game = 1, stick = 20000, frame_(1), art_begins(1), frame_(1);
    CHECK(squad_control_route() == CONTROL_WAIT && squad_control_keeps(SQUAD_ACT_ART) && !squad_control_keeps(54), "an art that began as the stick took over: the held AI's next one is dropped, not queued");

    static const struct { uint32_t act, arg, stays; } LEFT[] = {{SQUAD_ACT_ART, 3, 0}, {SQUAD_ACT_REVIVE, 0, 0}, {SQUAD_ACT_OVERDRIVE, 80, 0}, {SQUAD_ACT_OVERDRIVE, 0, 1}, {ACT_WALK, 0, 1}};
    for (int k = 0; k < 10; k++) {   // as they are held, and as they are let go
        const uint32_t act = LEFT[k / 2].act;
        fresh();
        if (k & 1) frame_(3), stick = 20000;
        AT(ai, SQUAD_AI_QUEUED) = act, AT(ai, SQUAD_AI_QUEUED_SLOT) = LEFT[k / 2].arg, frame_(1);
        CHECK(squad_control_running() && AT(ai, SQUAD_AI_QUEUED) == (LEFT[k / 2].stays ? act : 0), "act %u is asked for anew, not done seconds later; the player's stays (%d)", act, k);
    }

    // the player's art
    fresh(), AT(slots, 0xc) = 2, buttons = PAD_A, frame_(3);
    CHECK(used_slot == -1 && ap.queued < 0, "A was down before it began");
    buttons = 0, frame_(2), press(PAD_A);
    CHECK(used_slot == 2 && !AT(ai, 0x150), "a press starts the art while the AI drives");
    fresh(), AT(slots, 0xc) = 2, frame_(3), AT(arts, 0x4c + 0x130 * 2) = 0, *(float *)(arts + 0x48 + 0x130 * 2) = 2.0f;
    frame_(1), press(PAD_A);
    CHECK(used_slot == -1 && ap.queued == 2, "one that recharges waits");
    CHECK(squad_control_route() == CONTROL_AI && !squad_control_keeps(SQUAD_ACT_ART), "orders go on until it is ready");
    AT(slots, 0xc) = 6, frame_(30);
    CHECK(ap.queued == 2, "the cursor went on, it still waits");
    can_use = 0, charge(), frame_(1);
    CHECK(squad_control_route() == CONTROL_WAIT && squad_control_keeps(SQUAD_ACT_ART) && !squad_control_keeps(54) && cancels, "ready: nothing else goes first");
    can_use = 1, frame_(1);
    CHECK(used_slot == 2 && AT(slots, 0xc) == 6 && ap.queued < 0, "then it starts");
    frame_(2);
    CHECK(went_off == 52, "the player's own art went off: its wait for a side is over (%d)", went_off);
    fresh(), AT(slots, 0xc) = 2, frame_(3), AT(arts, 0x4c + 0x130 * 2) = 0, *(float *)(arts + 0x48 + 0x130 * 2) = 9.0f, frame_(1), press(PAD_A);
    CHECK(ap.queued < 0, "too long a recharge: refused");
    fresh(), AT(slots, 0xc) = 2, objections = SQUAD_NO_TP, can_use = 0, frame_(3), press(PAD_A);
    CHECK(ap.queued < 0, "too little TP: refused");
    fresh(), AT(slots, 0xc) = 2, objections = SQUAD_OUT_OF_REACH, can_use = 0, frame_(3), press(PAD_A);
    CHECK(queued_n == 1 && AT(ai, SQUAD_AI_QUEUED) == SQUAD_ACT_ART && AT(ai, SQUAD_AI_QUEUED_SLOT) == 2 && squad_control_keeps(54), "out of reach: the AI walks them in");
    frame_(135);
    CHECK(ap.queued < 0 && !AT(ai, SQUAD_AI_QUEUED), "a walk that gets nowhere ends");
    CHECK(!squad_control_queues(), "what comes next is somebody else's");
    fresh(), AT(slots, 0xc) = 2, can_use = 0, frame_(3), press(PAD_A), frame_(60), clock_ns += 9000 * MS, frame_(60);
    CHECK(ap.queued == 2, "a menu in between is no time");
    frame_(140);
    CHECK(ap.queued < 0, "the rest of the four seconds is");
    PTR(image, HINTS, 0), can_use = 1, fresh(), PTR(image, HINTS, 0), frame_(3), press(PAD_A);
    CHECK(used_slot == 0, "a game without the hints");
    fresh(), AT(slots, 0xc) = 2, can_use = 0, frame_(3), press(PAD_A), why = 0, frame_(260);
    CHECK(ap.queued < 0 && squad_control_route() == CONTROL_AI, "dropped after four seconds");
    fresh(), AT(slots, 0xc) = 2, frame_(3), why = 8, press(PAD_A), stick = 20000, frame_(3);
    CHECK(used_slot == -1 && !holds, "Battle Commands have the pad");
    fresh(), frame_(3), stick = 20000, frame_(2), art_begins(1), frame_(1);
    CHECK(squad_control_route() == CONTROL_WAIT, "an art the player started themself: orders wait");
    stick = 0, frame_(100);
    CHECK(squad_control_route() == CONTROL_WAIT, "as long as it runs");
    arts[0x64 + 0x130] = 1, frame_(1);
    CHECK(squad_control_route() == CONTROL_AI, "and no longer");

    // the player's foe
    fresh(), frame_(40), press(PAD_R);
    CHECK(squad_control_route() == CONTROL_WAIT, "R: orders wait for the pick");
    AT(actor, 0x138) = 102, frame_(1);
    CHECK(squad_control_foe() == 102, "picked");
    frame_(40);
    CHECK(squad_control_route() == CONTROL_AI && squad_control_foe() == 102, "and it stays");
    foe_down = 1, frame_(1);
    CHECK(!squad_control_foe(), "until it falls");
    fresh(), frame_(40), AT(actor, 0x138) = 102, frame_(1);
    CHECK(!squad_control_foe(), "a change without R is the game's");

    // R during an art, which the game refuses
    fresh(), frame_(40), in_an_art = 1, press(PAD_R), frame_(60);
    CHECK(!nexts && squad_control_route() == CONTROL_WAIT, "kept as long as the art runs, and no new one is started");
    in_an_art = 0, next_refuses = 1, frame_(3);
    CHECK(nexts == 3 && squad_control_route() == CONTROL_WAIT, "asked until the game takes it (%d)", nexts);
    next_refuses = 0, frame_(1);
    CHECK(nexts == 4 && squad_control_foe() == 102, "then it is the player's pick in the same step: squad_exec.c puts back a target that isn't (%d)", nexts);
    frame_(60);
    CHECK(nexts == 4 && squad_control_route() == CONTROL_AI, "once");
    fresh(), frame_(40), press(PAD_R), frame_(60);
    CHECK(!nexts && squad_control_route() == CONTROL_AI, "without an art the game's answer stands");
    fresh(), frame_(40), in_an_art = 1, buttons = PAD_R, frame_(5), in_an_art = 0, buttons = 0, frame_(1), AT(actor, 0x138) = 102, frame_(40);
    CHECK(!nexts && squad_control_foe() == 102, "over before R came up: the game took it, no second step");
    fresh(), frame_(40), in_an_art = 1, buttons = PAD_R, frame_(5), buttons = PAD_R | 1, frame_(3), buttons = PAD_R, frame_(3), buttons = 0, frame_(20), in_an_art = 0, frame_(60);
    CHECK(!nexts, "R with another button is no pick");
    fresh(), frame_(40), in_an_art = 1, press(PAD_R), frame_(260), in_an_art = 0, frame_(60);
    CHECK(!nexts && squad_control_route() == CONTROL_AI, "forgotten after four seconds");
    fresh(), frame_(40), in_an_art = 1, press(PAD_R), frame_(20), AT(actor, 0x138) = 102, frame_(2), in_an_art = 0, frame_(60);
    CHECK(!nexts, "the foe fell and the game moved on");
    fresh(), frame_(40), in_an_art = 1, why = 8, press(PAD_R), frame_(5), why = 0, in_an_art = 0, frame_(60);
    CHECK(!nexts, "R in Battle Commands");
    fresh(), frame_(40), in_an_art = 1, press(PAD_R), frame_(5), who = 0, frame_(2), who = 5, in_an_art = 0, frame_(60);
    CHECK(!nexts, "gone with the control");

    // R while a Soul Challenge is up, which the game does not take either
    fresh(), frame_(40), why = PAD_PROMPT, press(PAD_R), frame_(10);
    CHECK(nexts == 1 && squad_control_foe() == 102, "given again, the prompt still up (%d)", nexts);
    frame_(60);
    CHECK(nexts == 1, "once");
    fresh(), frame_(40), why = PAD_PROMPT, pad_(1, PAD_R, why), AT(actor, 0x138) = 102, pad_(1, 0, why), frame_(60);
    CHECK(!nexts && squad_control_foe() == 102, "nor after a tap the game took before this step");
    fresh(), frame_(40), why = PAD_PROMPT, press(PAD_R), AT(actor, 0x138) = 102, frame_(60);
    CHECK(!nexts && squad_control_foe() == 102, "the game took it after all: no second step");
    fresh(), frame_(40), in_an_art = 1, why = PAD_PROMPT, press(PAD_L), frame_(20);
    CHECK(!nexts, "in an art as well: after the art");
    in_an_art = 0, frame_(2);
    CHECK(nexts == 1 && prevs == 1, "then L, its own way");

    fresh(), frame_(40), why = PAD_PROMPT, buttons = PAD_R, frame_(5), why = buttons = 0, frame_(1), AT(actor, 0x138) = 102, frame_(60);
    CHECK(!nexts && squad_control_foe() == 102, "the prompt went before R came up: the game took it");
    fresh(), frame_(40), buttons = PAD_R, frame_(5), why = PAD_PROMPT, frame_(2), buttons = 0, frame_(10);
    CHECK(nexts == 1, "the prompt came while R was down (%d)", nexts);

    // what a kept press goes before, and what ends it
    fresh(), frame_(40), in_an_art = 1, press(PAD_R), frame_(2);
    CHECK(squad_control_picking(&cpu), "the script leaves the target alone meanwhile");
    foes[0][0xb4] = 0;
    CHECK(!squad_control_picking(&cpu), "unless it has fallen");
    fresh(), frame_(40);
    CHECK(!squad_control_picking(&cpu), "or nobody picks");
    fresh(), frame_(40), in_an_art = 1, AT(slots, 0xc) = 2, press(PAD_R), frame_(2), art_begins(4), frame_(1), press(PAD_A), frame_(1), arts[0x64 + 0x130 * 4] = 1, frame_(60);
    CHECK(used_slot == -1 && ap.queued == 2 && !nexts, "the player's art waits for their foe too (%d, %d)", used_slot, ap.queued);
    in_an_art = 0, frame_(3);
    CHECK(nexts == 1 && used_slot == 2 && AT(actor, 0x138) == 102, "then goes to that one (%d, %d)", nexts, used_slot);
    fresh(), frame_(40), in_an_art = 1, press(PAD_R), frame_(3), why = PAD_COMMANDS, frame_(3), why = 0, in_an_art = 0, frame_(60);
    CHECK(!nexts && squad_control_route() == CONTROL_AI, "Battle Commands end it");


    // the AI's own art act and the player's art
    fresh(), frame_(3), AT(slots, 0xc) = 2, far_slots = 1 << 5, ai_acts(5), frame_(2), press(PAD_A), frame_(1);
    CHECK(used_slot == 2 && holds == 1 && releases == 2 && !AT(ai, 0x150), "the AI only walks in for its art: the player's goes first (%d, %d)", used_slot, holds);
    fresh(), frame_(3), AT(slots, 0xc) = 2, can_use = 0, far_slots = 1 << 5 | 1 << 2, ai_acts(5), frame_(2), press(PAD_A), frame_(1);
    CHECK(AT(ai, SQUAD_AI_QUEUED) == SQUAD_ACT_ART && AT(ai, SQUAD_AI_QUEUED_SLOT) == 2 && ap.walk == 3, "and walks in for that one instead");
    AT(ai, SQUAD_AI_QUEUED) = 0, ai_acts(2), holds = 0, frame_(20);
    CHECK(!holds && ap.walk == 3 && ap.queued == 2, "which nothing of ours cuts short (%d)", holds);
    fresh(), frame_(3), AT(slots, 0xc) = 2, ai_acts(5), frame_(2), press(PAD_A), frame_(5);
    CHECK(used_slot == -1 && !holds && ap.queued == 2, "in reach its art starts in a moment: it is left alone");
    art_begins(5), frame_(20);
    CHECK(used_slot == -1 && !holds, "and while it runs");
    arts[0x64 + 0x130 * 5] = 1, frame_(1);
    CHECK(used_slot == 2 && !holds, "over, though the AI's act goes on: the player's starts");

    // L or R still down as the art before it ends
    fresh(), frame_(40), in_an_art = 1, can_use = 0, AT(slots, 0xc) = 2, art_begins(4), frame_(1), press(PAD_A), frame_(1), buttons = PAD_R, frame_(3);
    can_use = 1, arts[0x64 + 0x130 * 4] = 1, in_an_art = 0, frame_(10);
    CHECK(used_slot == -1 && ap.queued == 2, "R is down: the art waits for the pick");
    buttons = 0, frame_(2);
    CHECK(used_slot == -1, "and for the game's answer as R comes up");
    AT(actor, 0x138) = 102, frame_(1);
    CHECK(used_slot == 2 && squad_control_foe() == 102, "then it goes to that foe");
    fresh(), frame_(40), AT(slots, 0xc) = 2, can_use = 0, press(PAD_A), buttons = PAD_R, frame_(3), AT(actor, 0x138) = 102, can_use = 1, frame_(10);
    CHECK(used_slot == -1 && ap.queued == 2, "the target moved by itself while R is down: R is still to come up");
    fresh(), frame_(40), AT(slots, 0xc) = 2, can_use = 0, press(PAD_A), can_use = 1, press(PAD_R), frame_(4);
    CHECK(used_slot == -1, "no answer yet");
    frame_(6);
    CHECK(used_slot == 2, "no other foe to pick: it starts after a moment");

    fresh(), frame_(40), AT(slots, 0xc) = 2, can_use = 0, press(PAD_A), buttons = PAD_R, frame_(3), AT(actor, 0x138) = 102, frame_(3), can_use = 1, buttons = 0, frame_(4);
    CHECK(used_slot == -1, "and for the answer to it, from the foe it is at by then");
    AT(actor, 0x138) = 101, frame_(1);
    CHECK(used_slot == 2 && squad_control_foe() == 101, "then it starts");

    // the walk of the player's art, and what comes in between
    fresh(), frame_(3), AT(slots, 0xc) = 2, ai_acts(5), art_begins(5), frame_(2), press(PAD_A), can_use = 0, arts[0x64 + 0x130 * 5] = 1, frame_(1), ai_acts(6), can_use = 1, frame_(3);
    CHECK(used_slot == -1 && !holds && ap.queued == 2, "the AI's next art, right after the one before, is about to start as well");
    fresh(), frame_(3), AT(slots, 0xc) = 2, ai_acts(5), art_begins(5), frame_(2), press(PAD_A), ai_acts(6), frame_(2), arts[0x64 + 0x130 * 5] = 1, frame_(3);
    CHECK(used_slot == -1 && !holds && ap.queued == 2, "also when its act begins while the one before still runs");
    fresh(), frame_(3), AT(slots, 0xc) = 2, far_slots = 1 << 2, ai_acts(2), art_begins(2), frame_(2), arts[0x64 + 0x130 * 2] = 1, frame_(1), charge(), frame_(1), press(PAD_A), holds = 0;
    CHECK(ap.walk == 3, "the same art again, now too far off");
    AT(ai, SQUAD_AI_QUEUED) = 0, ai_acts(2);
    for (int i = 0; i < 60; i++) *(float *)(actor + 0x50) += 1, frame_(1);
    CHECK(!holds && ap.walk == 3, "is a new act too (%d)", holds);
    fresh(), frame_(3), AT(slots, 0xc) = 2, far_slots = 1 << 2, ai_acts(5), art_begins(5), frame_(2), press(PAD_A), arts[0x64 + 0x130 * 5] = 1, frame_(1);
    CHECK(ap.walk == 3 && walk_queued(2), "the AI's art is over, its act isn't: the walk begins");
    holds = 0, AT(ai, SQUAD_AI_QUEUED) = 0, ai_acts(2);
    for (int i = 0; i < 120; i++) *(float *)(actor + 0x50) += 1, frame_(1);
    CHECK(!holds && ap.walk == 3, "and goes on as a new act (%d)", holds);
    buttons = PAD_R, frame_(2);
    CHECK(holds == 1 && !ap.walk && ap.queued == 2 && !AT(ai, SQUAD_AI_ACT) && !AT(ai, SQUAD_AI_QUEUED), "R goes down: no step further to this foe (%d)", holds);
    buttons = 0, frame_(1), AT(actor, 0x138) = 102, frame_(2);
    CHECK(ap.walk == 3 && walk_queued(2), "to the one they picked instead");
    fresh(), frame_(3), AT(slots, 0xc) = 2, far_slots = 1 << 2, press(PAD_A), AT(ai, SQUAD_AI_QUEUED) = 0, ai_acts(2);
    for (int i = 0; i < 290; i++) *(float *)(actor + 0x50) += 1, frame_(1);
    stick = 20000, frame_(20);
    CHECK(ap.queued == 2 && !ap.walk, "the stick late in a walk: the art still waits");
    fresh(), frame_(3), AT(slots, 0xc) = 2, far_slots = 1 << 2, AT(ai, SQUAD_AI_ACT) = ACT_WALK, AT(ai, SQUAD_AI_QUEUED) = SQUAD_ACT_OVERDRIVE, press(PAD_A), frame_(5);
    CHECK(AT(ai, SQUAD_AI_QUEUED) == SQUAD_ACT_OVERDRIVE && ap.queued == 2, "the player's Overdrive goes first");
    AT(ai, SQUAD_AI_QUEUED) = 0, frame_(1);
    CHECK(walk_queued(2), "then the walk");
    AT(ai, SQUAD_AI_QUEUED) = SQUAD_ACT_OVERDRIVE, AT(ai, SQUAD_AI_QUEUED_SLOT) = 0, frame_(150);
    CHECK(ap.queued == 2, "Overdrive in the walk's place: standing still meanwhile is no reason to give up");

    // a pick when the foe before doesn't count as fighting, or has fallen
    fresh(), frame_(40), press(PAD_R), not_fighting = 1, AT(actor, 0x138) = 102, frame_(1);
    CHECK(squad_control_foe() == 102, "the one before only stands near: still a pick");
    fresh(), frame_(40), in_an_art = 1, press(PAD_R), frame_(5), foes[0][0xb4] = 0, in_an_art = 0, frame_(10);
    CHECK(nexts == 1 && squad_control_foe() == 102, "the kept press counts though the foe before fell meanwhile");
    fresh(), frame_(40), in_an_art = none_to_pick = 1, press(PAD_R), frame_(5), in_an_art = 0, frame_(60);
    CHECK(nexts == 1 && !squad_control_foe() && squad_control_route() == CONTROL_AI, "no other foe: asked once, and the mod goes on");

    // what was pressed in a menu while the battle stood still
    fresh(), frame_(40), AT(slots, 0xc) = 2, menu_(5, 0), menu_(3, PAD_A), menu_(3, 0), menu_(3, PAD_R), menu_(3, 0), frame_(40);
    CHECK(used_slot == -1 && ap.queued < 0 && !nexts && squad_control_route() == CONTROL_AI, "is nothing in the fight (%d)", used_slot);
    fresh(), frame_(40), AT(slots, 0xc) = 2, menu_(5, PAD_A), press(PAD_A), frame_(5);
    CHECK(used_slot == -1, "nor is a button held out of it");

    // Battle Commands with a pick and an art waiting
    fresh(), frame_(40), in_an_art = 1, AT(slots, 0xc) = 2, press(PAD_R), frame_(2), art_begins(4), frame_(1), press(PAD_A), frame_(1), why = PAD_COMMANDS, frame_(3);
    CHECK(ap.queued < 0 && !ap.pick_ns, "the art was for the pick: both go");
    arts[0x64 + 0x130 * 4] = 1, in_an_art = 0, frame_(60);
    CHECK(used_slot == -1 && !nexts, "and nothing starts at the old foe");

    // the player's own Overdrive command, while they steer a character whose arts the game's AI chooses
    fresh(), frame_(3), game = 1, stick = 20000, frame_(1), AT(ai, SQUAD_AI_QUEUED) = SQUAD_ACT_OVERDRIVE, AT(ai, SQUAD_AI_QUEUED_SLOT) = 0, frame_(5);
    CHECK(AT(ai, SQUAD_AI_QUEUED) == SQUAD_ACT_OVERDRIVE, "stays");
    AT(ai, SQUAD_AI_QUEUED_SLOT) = 80, frame_(1);
    CHECK(!AT(ai, SQUAD_AI_QUEUED), "the AI's doesn't");

    // L is R the other way round
    fresh(), frame_(40), press(PAD_L);
    CHECK(squad_control_route() == CONTROL_WAIT, "L: orders wait for the pick");
    AT(actor, 0x138) = 102, frame_(1);
    CHECK(squad_control_foe() == 102, "picked with L");
    fresh(), frame_(40), in_an_art = 1, press(PAD_L), frame_(10), in_an_art = 0, frame_(10);
    CHECK(nexts == 1 && prevs == 1 && squad_control_foe() == 102, "kept through an art, and given again its own way");
    fresh(), frame_(40), in_an_art = 1, press(PAD_L), frame_(5), press(PAD_R), frame_(10), in_an_art = 0, frame_(10);
    CHECK(nexts == 1 && !prevs, "the last one counts");
    fresh(), frame_(40), buttons = PAD_R | 0x1000, frame_(60);
    CHECK(squad_control_route() == CONTROL_AI && !squad_control_keeps(SQUAD_ACT_ART), "held with another button it is something else, and the mod goes on");
    fresh(), frame_(40), in_an_art = 1, press(PAD_L | PAD_R), frame_(10), in_an_art = 0, frame_(10);
    CHECK(!nexts, "both at once is no pick");
    fresh(), frame_(40), in_an_art = 1, press(PAD_R), frame_(2);
    CHECK(squad_control_keeps(SQUAD_ACT_ART) && !squad_control_keeps(54), "while a pick waits the game's own AI starts no art either");
    in_an_art = 0, frame_(60);
    CHECK(!squad_control_keeps(SQUAD_ACT_ART), "and then it may again");

    // MINUS
    fresh(), who = 0, listened = 1, minus = 0, frame_(2);
    buttons = PAD_MINUS, frame_(31);
    CHECK(!minus, "not yet");
    frame_(100);
    CHECK(minus == 1, "once a hold (%u)", minus);
    buttons = 0, frame_(1), buttons = PAD_MINUS, frame_(20), buttons = 0, frame_(1);
    CHECK(minus == 1, "a tap");
    buttons = PAD_MINUS, why = 0xf, frame_(20), why = 0, frame_(60);
    CHECK(minus == 1, "a hold that began on the map");
    buttons = 0, frame_(1), buttons = PAD_MINUS, frame_(10), buttons |= 0x200, frame_(2), buttons = PAD_MINUS, frame_(60);
    CHECK(minus == 1, "with another button");
    buttons = 0, frame_(1), buttons = PAD_MINUS, why = PAD_PROMPT, frame_(60);
    CHECK(minus == 2, "a Soul Challenge is no reason");
    listened = 0, buttons = 0, frame_(1), buttons = PAD_MINUS, frame_(60);
    CHECK(minus == 2, "nobody hears it");

    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
