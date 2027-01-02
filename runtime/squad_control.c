// The controlled character driven by a chooser: see runtime/squad_control.h. What the game does here:
// - An AI object's hold count (+0x150) keeps its update from running. Its message handler main+0x4c71c takes type 9, hold, and type 11, release and
//   enter battle. Released outside battle mode (actor +0x2c0 is 0: the weapon is away) it would leave the fight, so the release waits for that.
// - The stick moves the character only while the AI is held; the rest of the pad works either way.
// - A in a fight calls main+0x20499c(actor, slot, 0): the can-use check main+0x203894, which reads the slot from the palette's cursor, then the art.
//   A failed check plays the buzzer and asks for the "get closer" hint, so the check is asked first and the hint put back.
// - R let go calls main+0x204340(actor), the next target, and L main+0x2043dc, the one before. They do nothing during an art (flag 0x5a of the character's action), and the game
//   doesn't call them while a Soul Challenge is up. A chooser starts one art after another, and prompts come with them: a press lost to either is
//   kept and given again, after the art.
#include "squad_control.h"
#include "squad_exec.h"
#include "squad_position.h"
#include "pad_step.h"
#include "cpu.h"
#include "host.h"
#include "input.h"
#include "platform/platform.h"
#include <math.h>
#include <string.h>

#ifndef MAIN   // (the check has its own)
#define MAIN 0x7000000000ull
#endif
#define MS 1000000ull
enum { USE_ART = 0x20499c, CAN_USE = 0x203894, PALETTE_STATE = 0x1eefc4, AI_MGR = 0x1dfb610, HINTS = 0x1f90520, AI_MSG = 0x4c71c,
       NEXT_TARGET = 0x204340, PREV_TARGET = 0x2043dc, ACTION_FLAG = 0x1f81e4, FLAG_ART = 0x5a,
       MSG_HOLD = 9, MSG_RELEASE_BATTLE = 11, STICK_DEAD = 8000, SLOTS = 8, NO_ART = 9 };
enum { ACT_CLOSE = 183, ACT_WALK = 192 };   // the AI's own moves between arts: closing up, pacing about
#define PAD_PICKS ((uint32_t)(PAD_L | PAD_R))
#define INPUT_HOLD_NS (400 * MS)   // the player keeps the controls this long after the stick goes back to center
#define START_NS (500 * MS)        // an art just started may not show as running yet
#define PICK_NS (500 * MS)         // a target that moves this soon after L or R is the player's pick; orders wait for it
#define PICK_AGAIN_NS (100 * MS)   // the game's own answer comes first
#define QUEUE_NS (4000 * MS)       // the player's art, or their L or R, waits at most this long,
#define WALK_NS (8000 * MS)        // or this long while the character walks in for it
#define STUCK_NS (2000 * MS)       // a walk that gets nowhere for this long is given up

static int tracing;
void squad_control_trace(int on) { tracing = on; }

static struct {
    uint64_t ai, actor;       // the character's AI object while a chooser drives them (0: nobody does)
    uint32_t handle;
    int row, released;   // released: the AI drives; else the player has the controls
    uint64_t step_ns, input_ns, art_ns, button_ns, fired_ns, start_ns;
    int steer;                // the stick moves them and no art of the player's own runs: orders go through the palette
    int fired;                // the slot an order last started through the palette: its recharge is not the player's doing
    int queued, queued_ready;   // the slot the player asked for that the game could not take yet (-1); charged
    uint64_t queued_ns;
    int walk;                 // that slot + 1 while the AI walks in for it
    uint64_t walk_ns, walk_on_ns;
    float walk_x, walk_z;     // where they last got on
    int act_ran, act_slot;    // the AI's art act, for this slot (-1: no such act), has had its art running
    int manual;               // the player's own art is running
    uint32_t last_foe, player_foe;
    uint32_t pick_down;       // L or R, held alone
    int refused;              // an art ran meanwhile, or a Soul Challenge was up
    uint32_t pick_with;
    uint64_t pick_ns;         // a press of it that the game refused waits since then,
    uint32_t pick_foe;        // to move on from this foe
    uint8_t charged[SLOTS];
    int manuals, fires;
} ap = {.queued = -1, .fired = -1, .act_slot = -1};
static int slot_art[SLOTS], queues;
static uint32_t *msg;                       // where the game can read it
static void (*cancel_order)(void);

static uint64_t rd64(uint64_t a) { return a ? *(volatile uint64_t *)(uintptr_t)a : 0; }
static uint32_t rd32(uint64_t a) { return a ? *(volatile uint32_t *)(uintptr_t)a : 0; }
static uint8_t rd8(uint64_t a) { return a ? *(volatile uint8_t *)(uintptr_t)a : 0; }
static float rdf(uint64_t a) { return a ? *(volatile float *)(uintptr_t)a : 0; }
static void wr32(uint64_t a, uint32_t v) { *(volatile uint32_t *)(uintptr_t)a = v; }

typedef struct { uint64_t x[31]; __uint128_t v[8]; } Regs;
static uint64_t call(Cpu *c, uint64_t fn, int n, uint64_t a, uint64_t b, uint64_t d, uint64_t e, uint64_t f) {   // the registers stay as they were
    Regs r;
    memcpy(r.x, c->x, sizeof r.x), memcpy(r.v, c->v, sizeof r.v);
    const uint64_t out = rt_call(c, fn, n, a, b, d, e, f);
    memcpy(c->x, r.x, sizeof r.x), memcpy(c->v, r.v, sizeof r.v);
    return out;
}

// ---- The AI let go and held
static void send(Cpu *c, uint64_t ai, uint32_t foe, int type) {
    if (!msg) msg = mem_kernel_alloc(32, 16);
    if (!msg) return;
    msg[0] = foe, msg[1] = ap.handle, msg[2] = 1, msg[3] = (uint32_t)type, msg[4] = 0;
    call(c, MAIN + AI_MSG, 2, ai, (uint64_t)(uintptr_t)msg, 0, 0, 0);
}

static int ai_lives(void) {   // the AI manager still has the object: a list of 16-byte nodes, by index
    const uint64_t mgr = MAIN + AI_MGR;
    for (int i = rd8(mgr + 0x21), n = 0; i && n < 128; i = rd8(mgr + 0x18 + 16 * (uint64_t)i + 9), n++)
        if (rd64(mgr + 0x18 + 16 * (uint64_t)i) == ap.ai) return rd32(ap.ai + 8) == ap.handle;
    return 0;
}

static void trace(const char *what, int slot) {
    if (tracing) rt_log("squad control: pc %d: %s, slot %d at %.1f %.1f, pad %#x, %.3f s", ap.row, what, slot, (double)rdf(ap.actor + 0x50), (double)rdf(ap.actor + 0x58), pad_step.why, (double)kern_now_ns() / 1e9);
}

// What the script asked for before or while the AI is held would start seconds later, and until then it asks for nothing more. The player's own
// Overdrive command (argument 0) stays.
static int players_overdrive(void) { return rd32(ap.ai + SQUAD_AI_QUEUED) == SQUAD_ACT_OVERDRIVE && !rd32(ap.ai + SQUAD_AI_QUEUED_SLOT); }
static void clear_queue(void) {
    const uint32_t act = rd32(ap.ai + SQUAD_AI_QUEUED);
    if (act == SQUAD_ACT_ART || act == SQUAD_ACT_REVIVE || (act == SQUAD_ACT_OVERDRIVE && !players_overdrive())) wr32(ap.ai + SQUAD_AI_QUEUED, 0);
}

static void release(Cpu *c, uint32_t foe) {
    clear_queue();
    send(c, ap.ai, foe, MSG_RELEASE_BATTLE);
    ap.released = 1;
}

static int walk_queued(int slot) { return rd32(ap.ai + SQUAD_AI_QUEUED) == SQUAD_ACT_ART && (int)rd32(ap.ai + SQUAD_AI_QUEUED_SLOT) == slot; }
static void walk_off(void) {
    if (ap.walk && walk_queued(ap.walk - 1)) wr32(ap.ai + SQUAD_AI_QUEUED, 0);
    if (ap.walk) ap.queued_ns = kern_now_ns();   // an art that still waits has its time without a walk from here
    ap.walk = 0;
}

static void hand_back(Cpu *c) {
    if (ai_lives()) {   // (gone with a change of the party: nothing to hold)
        walk_off();     // the stick ends a walk; the player's art still waits
        send(c, ap.ai, 0, MSG_HOLD);
        cancel_order();
        clear_queue();
    }
    ap.released = 0;
}

void squad_control_end(Cpu *c, const char *why) {
    if (!ap.ai) return;
    if (ap.released) hand_back(c);
    if (tracing) rt_log("squad control: pc %d: ends (%s) after %.1f s; %d arts of the player's, %d started while they steered", ap.row, why,
           (double)(kern_now_ns() - ap.start_ns) / 1e9, ap.manuals, ap.fires);
    ap.ai = ap.actor = 0, ap.player_foe = 0, ap.queued = -1, ap.steer = ap.walk = 0;
    pad_step_use(NULL);
}

// ---- The palette: the first eight recharge records of 0x130 bytes: +0x38 the art, +0x48 the seconds left, +0x4c its state (1 charged, 0 not)
static uint64_t records(void) { return rd64(rd64(ap.actor + 0x1e0) + 0x12b8); }
static int read_slots(uint64_t rec, uint8_t st[SLOTS]) {   // 1: other arts than before
    int changed = 0;
    for (uint64_t i = 0; i < SLOTS; i++) {
        const int art = rec ? (int)rd32(rec + 0x38 + i * 0x130) : -1;
        changed |= art != slot_art[i], slot_art[i] = art;
        st[i] = rec && art > 0 ? (uint8_t)rd32(rec + 0x4c + i * 0x130) : NO_ART;
    }
    return changed;
}
// An art runs and the game takes no other yet: the record under way (+0x512c), whose byte +0x64 goes to 1 once the next may start.
static int art_running(uint64_t rec) {
    const int32_t r = rec ? (int32_t)rd32(rec + 0x512c) : -1;
    return r >= 0 && r < 40 && !rd8(rec + 0x64 + (uint64_t)r * 0x130);
}
static uint64_t palette(Cpu *c) { return call(c, MAIN + PALETTE_STATE, 1, ap.actor, 0, 0, 0, 0); }
static uint32_t cursor_at(Cpu *c) { const uint64_t pal = palette(c); return pal ? rd32(pal + 0xc) : SLOTS; }

static uint32_t against(Cpu *c, int slot) {
    int art[SQUAD_SLOTS];
    uint32_t why[SQUAD_SLOTS];
    squad_ai_palette(c, ap.actor, art, why);
    return why[slot];
}

static int palette_use(Cpu *c, int slot) {
    const uint64_t pal = palette(c), hints = rd64(MAIN + HINTS);
    if (!pal || slot < 0 || slot >= SLOTS) return 0;
    const uint32_t cursor = rd32(pal + 0xc);
    const uint8_t hint = hints ? rd8(hints + 0x1c4) : 0;
    wr32(pal + 0xc, (uint32_t)slot);
    const int ok = (call(c, MAIN + CAN_USE, 2, ap.actor, 0, 0, 0, 0) & 1) && (call(c, MAIN + USE_ART, 3, ap.actor, (uint64_t)slot, 0, 0, 0) & 1);
    if (!ok && hints && rd8(hints + 0x1c4) != hint) *(volatile uint8_t *)(uintptr_t)(hints + 0x1c4) = hint;
    wr32(pal + 0xc, cursor);
    return ok;
}

int squad_control_fire(Cpu *c, int slot) {
    const int ok = ap.ai && palette_use(c, slot);
    if (ok) ap.fired = slot, ap.fired_ns = kern_now_ns(), ap.fires++;
    return ok;
}

// ---- The player's art waits only for reach: the AI gets it as its next act, and the engine walks them in, as it does the squad
static void rehold(Cpu *c, uint32_t foe) { send(c, ap.ai, 0, MSG_HOLD), send(c, ap.ai, foe, MSG_RELEASE_BATTLE), ap.act_ran = 0; }   // ends the act under way
static void walk_replace(Cpu *c, uint64_t rec, uint32_t foe) {
    const int walking = ap.walk && ap.released && rd32(ap.ai + SQUAD_AI_ACT) == SQUAD_ACT_ART && !art_running(rec);
    walk_off();
    if (walking) rehold(c, foe);
}
static void walk_in(Cpu *c, int slot, uint32_t foe, uint64_t now) {
    if (players_overdrive()) return;   // there is room for one, and they asked for that too
    if (walk_queued(slot) || (ap.walk && now - ap.walk_ns < 300 * MS)) return;
    const uint32_t act = rd32(ap.ai + SQUAD_AI_ACT);
    if (act == ACT_CLOSE || act == ACT_WALK || act == SQUAD_ACT_ART) rehold(c, foe);   // a queued act waits for the one under way
    queues = 1, squad_ai_queue(c, ap.ai, SQUAD_ACT_ART, (uint32_t)slot, 90, 0), queues = 0;
    if (!ap.walk) ap.walk_on_ns = now, trace("walks in for the player's art", slot);
    ap.walk = slot + 1, ap.walk_ns = now;
}

// ---- The player's own foe
static int pickable(Cpu *c, uint32_t h) {   // one in the fight, or near enough to join it
    const uint64_t a = squad_ai_actor(h);
    if (!a || rd8(a + 0xb4) != 5 || squad_ai_down(c, a)) return 0;
    const float d = squad_view_distance(ap.actor, a);
    return squad_ai_fighting(a) || (d >= 0 && d < 50);
}
static int in_art(Cpu *c) {
    const uint64_t action = rd64(ap.actor + 0x1f8);
    return action && rd64(action + 0x20) && (call(c, MAIN + ACTION_FLAG, 2, action, FLAG_ART, 0, 0, 0) & 1);
}
static int picking(uint64_t now) { return ap.pick_ns || (ap.button_ns && now - ap.button_ns < PICK_NS); }   // orders wait for the player's pick
static void pick_again(Cpu *c, uint32_t pressed, int ours, uint32_t foe, uint64_t now) {
    const uint32_t b = (pressed | pad_step.held) & PAD_BUTTONS;
    if (pad_step.why & PAD_COMMANDS) {   // they went on to something else, and an art that waits for the pick goes with it
        if (ap.pick_ns || ap.pick_down) ap.queued = -1;
        ap.pick_ns = 0;
    }
    if (!ours) ap.pick_down = 0;
    else if (pressed & PAD_PICKS) ap.pick_down = pressed & PAD_PICKS, ap.refused = 0, ap.pick_ns = 0, ap.pick_foe = ap.last_foe;   // (a quick one may be answered already)
    if (ap.pick_down) {
        if (b & ~ap.pick_down || ap.pick_down == PAD_PICKS) ap.pick_down = 0;   // with another button it is something else
        else {
            ap.button_ns = now;   // (the game switches the target as it comes up)
            ap.refused |= in_art(c) || (pad_step.why & PAD_PROMPT);
            if (pad_step.held & ap.pick_down) ap.pick_foe = foe;   // (what the game moves on from as it comes up)
            else ap.pick_ns = ap.refused ? now : 0, ap.pick_with = ap.pick_down, ap.pick_down = 0;
        }
    }
    if (!ap.pick_ns) return;
    if (foe != ap.pick_foe || now - ap.pick_ns > QUEUE_NS) { ap.pick_ns = 0; return; }   // it moved, or too late to be what they meant
    if (!ours || now - ap.pick_ns < PICK_AGAIN_NS || in_art(c)) return;
    if (!(call(c, MAIN + (ap.pick_with == PAD_L ? PREV_TARGET : NEXT_TARGET), 1, ap.actor, 0, 0, 0, 0) & 1)) return;   // not now: asked again at the next step
    // (1 with the target unchanged: there is no other foe, as the game's own press would find)
    const uint32_t picked = rd32(ap.actor + 0x138);
    if (picked != foe && pickable(c, picked)) ap.player_foe = picked;   // theirs, whatever became of the one before
    if (tracing) rt_log("squad control: pc %d: %s again, %.2f s after the game lost it", ap.row, ap.pick_with == PAD_L ? "L" : "R", (double)(now - ap.pick_ns) / 1e9);
    ap.pick_ns = 0, ap.button_ns = now;
}
static void player_target(Cpu *c, uint32_t foe, uint64_t now) {
    if (foe != ap.last_foe) {
        if (tracing) rt_log("squad control: pc %d: target %08x to %08x, L or R %.2f s ago, pad %#x %.3f s", ap.row, ap.last_foe, foe,
                            ap.button_ns ? (double)(now - ap.button_ns) / 1e9 : -1.0, pad_step.why, (double)now / 1e9);
        // moved right after L or R while the one before still stands: not the game moving on from a fallen foe
        if (now - ap.button_ns < PICK_NS && pickable(c, ap.last_foe) && pickable(c, foe)) {
            ap.player_foe = foe;
            if (tracing) rt_log("squad control: pc %d: the player picked foe %08x (was %08x)", ap.row, foe, ap.last_foe);
        }
    }
    ap.last_foe = foe;
    if (ap.player_foe && !pickable(c, ap.player_foe)) {   // the chooser's again
        if (tracing) rt_log("squad control: pc %d: the player's foe %08x is out of the fight", ap.row, ap.player_foe);
        ap.player_foe = 0;
    }
}

static int stick_held(void) {
    int32_t lx, ly;
    input_game_stick(&lx, &ly);
    return lx * lx + ly * ly > STICK_DEAD * STICK_DEAD;
}

// The pad's step goes on when the battle steps stop, as after a fight that ended between two of them.
static void watch(Cpu *c) {
    if (!ap.ai) return;
    const uint64_t a = squad_ai_controlled();
    if (a != ap.actor || rd32(a + 0x130) != ap.handle) squad_control_end(c, "another character is controlled");
    else if (!squad_ai_fighting(a)) squad_control_end(c, "the fight is over");
}

// ---- The player's art
// The AI's art act is only its way to the foe so far. One in reach is left alone: its art starts in a moment, and may have without showing yet.
static int walks_in(Cpu *c, const uint8_t st[SLOTS]) {
    const uint32_t slot = rd32(ap.ai + SQUAD_AI_ACT_SLOT);
    return slot < SLOTS && st[slot] && st[slot] != NO_ART && (against(c, (int)slot) & SQUAD_OUT_OF_REACH);
}
// L or R is down (button_ns and pick_foe follow it), its press is kept, or the game has yet to answer it: the art is for the foe they are picking.
static int art_waits_for_pick(uint32_t foe, uint64_t now) {
    return ap.pick_ns || (ap.button_ns && now - ap.button_ns < PICK_AGAIN_NS && foe == ap.pick_foe);
}
static void player_art(Cpu *c, uint64_t rec, const uint8_t st[SLOTS], uint32_t pressed, int used, int running, int ai_art, uint32_t foe, uint64_t now) {
    const int busy = ap.manual || running || ai_art || (ap.fired >= 0 && now - ap.fired_ns < START_NS);
    if (pressed & PAD_A) {
        const uint32_t cur = cursor_at(c);
        if (cur < SLOTS && slot_art[cur] > 0) {
            // one that can't happen soon is refused, as the game does (its own press has played the buzzer)
            const float left = st[cur] ? 0 : rdf(rec + 0x48 + (uint64_t)cur * 0x130);
            const uint32_t why = against(c, (int)cur);
            // while the player steers and no art runs, the game takes the press itself; only one out of reach waits
            if (ap.queued >= 0 || ap.released || busy || why == SQUAD_OUT_OF_REACH) {
                if (used == (int)cur) ap.manuals += ap.released, ap.queued = -1, trace("the player's art starts by the game", used);   // its own press, this frame
                else if (left <= (float)QUEUE_NS / 1e9f && !(why & (SQUAD_NO_TP | SQUAD_NO_WEAPON)) && (int)cur != ap.queued) {
                    walk_replace(c, rec, foe);
                    ap.queued = (int)cur, ap.queued_ns = now;
                    trace("the player's art waits its turn", (int)cur);
                } else if ((int)cur != ap.queued) trace("the player's art is refused", (int)cur);
            }
        }
    }
    if (ap.queued >= 0) {
        ap.queued_ready = st[ap.queued] && st[ap.queued] != NO_ART;
        if (ap.queued_ready && ap.released) cancel_order();   // it goes before an order that still waits
        if (used == ap.queued) ap.manuals += ap.released, ap.queued = -1, trace("the player's art starts by the game", used);   // its own press after all, or their AI
        else if (now - ap.queued_ns > (ap.walk ? WALK_NS : QUEUE_NS)) ap.queued = -1;
        else if (art_waits_for_pick(foe, now)) {   // not on the way to the foe they are leaving either
            if (ap.walk && !running && (walk_queued(ap.walk - 1) || (ai_art && walks_in(c, st)))) walk_replace(c, rec, foe);
        } else if (ap.queued_ready) {
            if (ai_art && !running && ap.released && !ap.walk && walks_in(c, st)) rehold(c, foe), ai_art = 0;   // the AI's own art makes way
            if (!ai_art && palette_use(c, ap.queued)) {
                ap.manuals++, trace("the player's art starts", ap.queued);
                if (!ap.released) ap.manual = 1, ap.art_ns = now;   // (steering: orders wait until it is over)
                ap.fired = ap.queued, ap.fired_ns = now, ap.queued = -1;
            } else if (!ai_art && ap.released && against(c, ap.queued) == SQUAD_OUT_OF_REACH) walk_in(c, ap.queued, foe, now);
        }
    }
    if (ap.walk && ap.queued >= 0 && !running) {
        const float x = rdf(ap.actor + 0x50), z = rdf(ap.actor + 0x58);
        if (fabsf(x - ap.walk_x) + fabsf(z - ap.walk_z) > 0.5f || players_overdrive()) ap.walk_x = x, ap.walk_z = z, ap.walk_on_ns = now;
        else if (now - ap.walk_on_ns > STUCK_NS) ap.queued = -1;
    }
    if (ap.walk && ap.queued < 0) {
        if (used == ap.walk - 1 || (ap.fired == ap.walk - 1 && ap.fired_ns == now)) walk_off();   // used: its art goes on
        else walk_replace(c, rec, foe);
    }
}

static void start(Cpu *c, const SquadMember *m, uint32_t foe, const uint8_t st[SLOTS], uint64_t now) {
    memset(&ap, 0, sizeof ap);
    ap.ai = m->ai, ap.actor = m->actor, ap.handle = rd32(m->actor + 0x130), ap.row = m->row;
    ap.queued = ap.fired = ap.act_slot = -1, ap.start_ns = now, ap.last_foe = foe;
    memcpy(ap.charged, st, SLOTS);
    pad_step_use(watch);
    if (tracing) rt_log("squad control: pc %d: a chooser drives them", ap.row);
    if (stick_held()) ap.input_ns = now, ap.steer = 1, clear_queue();   // the player is steering: the AI stays held for now
    else release(c, foe);
}

void squad_control_step(Cpu *c, const SquadMember *m, int who, int game_picks, void (*cancel)(void)) {
    cancel_order = cancel;
    if (ap.ai && (ap.ai != m->ai || ap.actor != m->actor)) squad_control_end(c, "another character is controlled");
    const int battle_mode = rd32(m->actor + 0x2c0) != 0;
    if (!ap.ai && (!who || !m->fighting || !battle_mode)) return;
    if (!who || !m->fighting || !battle_mode) { squad_control_end(c, !who ? "nobody chooses" : !m->fighting ? "the fight is over" : "the weapon is away"); return; }
    const uint64_t now = kern_now_ns(), keep = ap.actor;
    uint32_t foe = rd32(m->actor + 0x138);
    uint8_t st[SLOTS];
    ap.actor = m->actor;
    const uint64_t rec = records();
    const int swapped = read_slots(rec, st);
    ap.actor = keep;
    if (!ap.ai) {
        if ((foe & 0x8007ffffu) && rd32(m->ai + 0x150)) start(c, m, foe, st, now);
        return;
    }
    const uint64_t gap = ap.step_ns ? now - ap.step_ns : 0;
    ap.step_ns = now;
    if (gap > 250 * MS) {   // the battle stood still, as in a menu: no time passed for what waits
        uint64_t *const at[] = {&ap.input_ns, &ap.art_ns, &ap.button_ns, &ap.fired_ns, &ap.queued_ns, &ap.walk_ns, &ap.walk_on_ns, &ap.pick_ns};
        for (size_t i = 0; i < sizeof at / sizeof *at; i++)
            if (*at[i]) *at[i] += gap - 50 * MS;
    }
    if (swapped) memcpy(ap.charged, st, SLOTS), ap.fired = ap.queued = -1;   // what was seen or asked for by slot no longer holds
    pad_step.idle++;
    const int ours = !(pad_step.why & PAD_NOT_ARTS) && pad_step.idle < 10;   // (steps, not time: a slow frame is no reason)
    const uint32_t pressed = ours ? pad_step.presses : 0;
    pad_step.presses = 0;
    if (ours && stick_held()) ap.input_ns = now;
    if (tracing && (pressed & PAD_PICKS)) rt_log("squad control: pc %d: pressed %#x, target %08x, pad %#x %.3f s", ap.row, pressed, foe, pad_step.why, (double)now / 1e9);
    pick_again(c, pressed, ours, foe, now);
    foe = rd32(m->actor + 0x138);   // the pick counts in this very step: what comes after it puts the target back on the player's foe
    player_target(c, foe, now);

    int used = -1;   // an art of the palette went from charged to recharging
    for (int i = 0; i < SLOTS; i++)
        if (ap.charged[i] != NO_ART && ap.charged[i] && !st[i]) used = i;
    const int running = art_running(rec);
    int ai_art = rd32(ap.ai + SQUAD_AI_ACT) == SQUAD_ACT_ART;
    // the AI's art act goes on for most of a second after its art is over; then it stands in nobody's way
    const int act_slot = ai_art ? (int)rd32(ap.ai + SQUAD_AI_ACT_SLOT) : -1;
    ap.act_ran = ai_art && ((ap.act_ran && act_slot == ap.act_slot) || (running && (int)rd32(rec + 0x512c) == act_slot)), ap.act_slot = act_slot;
    if (ap.act_ran && !running) ai_art = 0;
    player_art(c, rec, st, pressed, used, running, ai_art, foe, now);

    if (used >= 0) squad_position_used(ap.ai, slot_art[used]);   // (the player's own, too)
    if (used >= 0 && used == ap.fired && now - ap.fired_ns < 3000 * MS) ap.fired = -1;
    else if (used >= 0 && !ap.released) ap.manual = 1, ap.art_ns = now, ap.manuals++;   // the player's own
    if (ap.manual && now - ap.art_ns > START_NS && (!running || now - ap.art_ns > 6000 * MS)) ap.manual = 0;
    const int player = ap.manual || (ap.input_ns && now - ap.input_ns < INPUT_HOLD_NS);
    ap.steer = player && !ap.manual;
    // the game's AI may choose, but a held one whose queue has a walk in it asks for nothing more
    const uint32_t waits = rd32(ap.ai + SQUAD_AI_QUEUED);
    if (!ap.released && ap.steer && game_picks && waits && waits != SQUAD_ACT_ART && !players_overdrive()) wr32(ap.ai + SQUAD_AI_QUEUED, 0);
    if (!player && !ap.released) release(c, foe), trace("the chooser has them", -1);
    else if (player && ap.released) trace(ap.manual ? "the player's art has them" : "the player steers", -1), hand_back(c);
    memcpy(ap.charged, st, SLOTS);
}

int squad_control_running(void) { return ap.ai != 0; }
int squad_control_route(void) {
    if (!ap.ai || (ap.queued >= 0 && ap.queued_ready) || picking(kern_now_ns())) return CONTROL_WAIT;
    return ap.released ? CONTROL_AI : ap.steer ? CONTROL_PALETTE : CONTROL_WAIT;
}
int squad_control_queues(void) { return queues; }
int squad_control_keeps(int act) {
    if (ap.ai && act == SQUAD_ACT_ART && picking(kern_now_ns())) return 1;
    if (ap.ai && !ap.released && !ap.steer && act == SQUAD_ACT_ART) return 1;   // held, and not for the palette either: the script asks again
    return ap.ai && ap.queued >= 0 && ((ap.queued_ready && act == SQUAD_ACT_ART) || (ap.walk && walk_queued(ap.walk - 1)));
}
int squad_control_picking(Cpu *c) { return ap.ai && picking(kern_now_ns()) && pickable(c, rd32(ap.actor + 0x138)); }
uint32_t squad_control_foe(void) { return ap.ai ? ap.player_foe : 0; }
