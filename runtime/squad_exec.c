// The squad executor: asks the chooser (squad_exec.h) what a member of the squad does next and carries it out inside the game's own AI calls.
// - A member is asked about six times a second, and when the game's AI wants its first art of a fight, so that an order takes the place of that
//   one. Its later requests go by the last answer, or ask when that is old.
// - Of the orders, the first that can happen now is carried out: an act goes into the game's own queue. An art whose only trouble is reach
//   counts as one that can: it is queued all the same and the engine walks the member in, before any order below it. Where the walk came to
//   nothing, the orders below get their turn for a while.
// - A waiting act is looked at every battle step: used, still queued, walking closer, or thrown away by the game. Only on a walk is the member
//   asked meanwhile.
// - An art that is to be used from behind its foe or from its side waits while the member goes there (squad_position.h).
// - A member kept on a foe is a lease of a second, renewed while its order comes back. The player's battle commands end it: Concentrate fire!
//   for as long as it stands, any other for a second, as some of them last all fight.
// - The game's own arts are held back for a member who has a chooser, its revives and Overdrive when the answer says so, unless an order leaves
//   the choice to the game. Everything else stays the game's.
// - The character the player controls has a chooser of its own, and is driven until that one passes (squad_control.h), by the same orders: the player's
//   stick, arts and foe go first.
// Members on foot only, and never another game's in co-op.
#include "squad_exec.h"
#include "cfg.h"
#include "cpu.h"
#include "host.h"
#include "squad_control.h"
#include "squad_position.h"
#include "test_hooks.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

int coop_players_elsewhere(uint64_t actor);   // coop_players.h, which needs the generated layout.h

#define MS 1000000ull
enum { PLACES = 4, FULL_TP = 3000 /* what a revive and Overdrive take */ };
#define UNHEARD 7                  // about a second of questions that reached no chooser (the frame's budget for them was spent): the player's character is theirs again
#define ASK_NS (155 * MS)          // ten battle steps at 60 frames a second, five at 30
#define WAIT_NS (4000 * MS)        // a queued act not begun by then is given up
#define FIRED_NS (500 * MS)        // an art started through the palette may take this long to show
#define LEASE_NS (1000 * MS)
#define WALK_GAIN_NS (1500 * MS)   // a walk goes on while it gains half a meter in this time
#define WALK_MAX_NS (10000 * MS)
#define WALK_REST_NS (1500 * MS)   // after a walk that came to nothing
#define STEER_GAIN_NS (2000 * MS)  // the same three for going straight in
#define STEER_MAX_NS (40000 * MS)
#define STEER_REST_NS (8000 * MS)
#define TRIED_NS (500 * MS)        // what stood in the way at another foe counts for so long, before the member turns to it again to look
#define AIM_NS (2000 * MS)         // a part not named again by then is the game's choice again

typedef struct { uint8_t tag, outcome, owner; uint64_t ns; } Recent;

typedef struct { uint32_t foe; uint64_t ns; uint32_t no[SQUAD_SLOTS]; } Tried;

typedef struct {
    uint64_t ai, actor;
    uint16_t row;
    uint8_t fighting, asked, driven;   // in a fight; asked in it; the chooser took this member at the last question
    uint8_t unheard;                   // questions in a row without an answer, not even a pass
    uint8_t game, mine;                // the last answer: ORDER_GAME or ORDER_GAME_NO_TP, 0 neither; MINE_*
    uint8_t costs_tp;                  // the palette slots whose arts do, at the last question
    uint8_t weapon[2], owner;          // owner: who chose for it last (SquadChooser)
    uint64_t next_ns, step_ns;         // when the next question is due; the last battle step
    // the act in the game's queue
    int pend, act, slot, art, tag, walk, fired, recent_at;   // fired: started through the palette, so it is never in that queue
    uint32_t named;                    // the foe the order of an art in the queue names, 0 none
    uint8_t refused;                   // the slots the palette refused in this question
    int again;                         // the act before was the same, and hadn't ended
    uint64_t pend_ns, walk_ns, walk_gain_ns, walk_rest_ns;   // walk_ns: its start, whatever its target since
    float walk_dist, walk_from;
    uint32_t walk_foe, bound;          // the target it goes to; the foe the order named for a walk or straight in, 0 none
    int walk_part;                     // where hits land on the way, also straight in: its own order's
    // the foe the member is kept on
    uint32_t foe;
    int hold_tag, hold_at, seen, holds, cmd_wait;      // hold_at: its index in this question; seen: its order came back in this question; holds: an ORDER_HOLD has taken in it; cmd_wait: a battle command has the target
    uint16_t cmds;                     // the battle commands at the last look
    uint64_t cmd_ns;                   // a new one has the target until then
    uint64_t lease_ns;
    // the first art of this question that only lacks reach
    int far_slot, far_art, far_tag, far_part, far_side;   // far_side: its side is still to be asked for
    uint32_t read_for;                 // the target its objections were read for
    uint32_t side, side_was;           // the foe an order named for an art that waits for its side: in this question, in the one before
    int sided;                         // an art of this question waits for its side
    Tried tried[SQUAD_FOES];           // other foes where nothing could go off
    uint32_t far_foe;
    // straight in, after the engine's own walk gave up at a foe
    uint32_t steer_foe;
    int steer_tag;
    uint64_t steer_ns, steer_gain_ns, steer_rest_ns;
    float steer_dist;
    // the part of its target the member's hits land on
    int aims, part;
    uint32_t aim_foe;                  // whose part that is
    uint64_t aim_ns;
    Recent recent[SQUAD_RECENT];
    int recent_n, used, thrown;
    uint8_t steered;                   // the player's own character, driven at the last step
} Drive;

static Drive drives[PLACES];
static _Atomic(SquadChooser *) choosers[2];   // for the squad, for the player's character
static SquadChooser *chooser_at(int place) { return atomic_load(&choosers[!place]); }
static int kind_at(int place) { return place ? CHOOSE_SQUAD : CHOOSE_PLAYER; }
static int anybody(void) { return atomic_load(&choosers[0]) || atomic_load(&choosers[1]); }
static atomic_int ending;   // CHOOSE_*, whose
static int follower = -1, busy;
static struct { uint64_t n, by_request, view_ns, choose_ns, carry_ns, max_ns, over, last_ns; } cost;
static int counting, tracing;   // XCX_SQUAD_PERF: 1 the cost, 2 each new answer and what the game itself asks for too

static uint32_t rd32(uint64_t a) { return a ? *(volatile uint32_t *)(uintptr_t)a : 0; }
static uint32_t target_of(const Drive *d) { return rd32(d->actor + 0x138); }
static int route_of(const Drive *d) { return d == &drives[0] ? squad_control_route() : CONTROL_AI; }
static uint32_t players_foe(const Drive *d) { return d == &drives[0] ? squad_control_foe() : 0; }
static double secs(uint64_t ns) { return (double)ns / 1e9; }

// ---- Keeping a member on a foe
static void let_go(Drive *d) { d->foe = 0, d->hold_tag = 0; }

static int commanded(Drive *d, uint64_t now) {
    const uint16_t are = (uint16_t)rd32(d->ai + SQUAD_AI_ORDERS);
    // (one given before a hold doesn't end it, but one while another has the target does count)
    if ((d->foe || now < d->cmd_ns || d->cmds & SQUAD_ORDER_FOCUS) && are & ~d->cmds & ~SQUAD_ORDER_FOCUS) d->cmd_ns = now + LEASE_NS;
    d->cmds = are;
    return (are & SQUAD_ORDER_FOCUS) || now < d->cmd_ns;
}

// 1: the member is on the foe and kept there; 0: it can't be.
static int keep_on(Cpu *c, Drive *d, uint32_t foe, int tag, uint64_t now) {
    const int ordered = commanded(d, now);
    if (tracing && ordered != d->cmd_wait) rt_log("squad choice: pc %d tag %d: a battle command %s the target %.3f s", d->row, tag, ordered ? "has" : "gives back", secs(now));
    if ((d->cmd_wait = ordered) || (players_foe(d) && players_foe(d) != foe)) return let_go(d), 0;
    if (target_of(d) != foe && !squad_ai_set_target(c, d->actor, foe)) return 0;
    if (tracing && d->foe != foe) rt_log("squad choice: pc %d tag %d is kept on foe %08x %.3f s", d->row, tag, foe, secs(now));
    d->foe = foe, d->hold_tag = tag, d->seen = 1, d->lease_ns = now + LEASE_NS;
    return 1;
}

// The hold still stands: asked when the game's scripts want another target, and by the battle step before each question.
static int held(Cpu *c, Drive *d) {
    if (d->foe && commanded(d, kern_now_ns())) d->cmd_wait = 1, let_go(d);
    if (d->foe && ((atomic_load(&ending) & kind_at((int)(d - drives))) || kern_now_ns() >= d->lease_ns || !squad_ai_fighting(d->actor) || !squad_ai_stands(c, d->foe) || squad_ai_down(c, d->actor)))
        let_go(d);
    return d->foe != 0;
}

// ---- The part of a foe that hits land on. The game sets it about every frame, through on_part.
static void aim(Cpu *c, Drive *d, int part, uint64_t now) {
    const int number = part == ORDER_PART_BREAK ? squad_view_part(c, target_of(d)) : 0, aims = part == ORDER_PART_BODY || number;   // (nothing left to break: the game's choice)
    if (tracing && (aims != d->aims || number != d->part)) rt_log("squad choice: pc %d %s part %d %.3f s", d->row, aims ? "aims at" : "is let go from", aims ? number : d->part, secs(now));
    d->aims = aims, d->part = number, d->aim_foe = target_of(d), d->aim_ns = now;
}

static uint32_t on_part(uint64_t actor, uint32_t part) {
    for (int i = 0; i < PLACES; i++)
        if (drives[i].actor == actor && drives[i].aims)   // (a part's number means nothing on another foe)
            return kern_now_ns() - drives[i].aim_ns < AIM_NS && (!drives[i].part || drives[i].aim_foe == rd32(actor + 0x138)) ? (uint32_t)drives[i].part : part;
    return part;
}

// ---- The act in the queue
static float foe_distance(const Drive *d) { return squad_view_distance(d->actor, squad_ai_actor(target_of(d))); }

static int is_current(const Drive *d, int act, int slot) { return (int)rd32(d->ai + SQUAD_AI_ACT) == act && (act != SQUAD_ACT_ART || (int)rd32(d->ai + SQUAD_AI_ACT_SLOT) == slot); }

static void queued(Drive *d, int act, int slot, int art, int tag, int walk, int fired, uint64_t now) {
    d->pend = 1, d->fired = fired, d->act = act, d->slot = slot, d->art = art, d->tag = tag, d->walk = walk, d->named = 0, d->pend_ns = d->walk_ns = now;
    d->walk_dist = 1e9f, d->walk_gain_ns = now, d->walk_foe = target_of(d);
    d->recent_at = d->recent_n++ % SQUAD_RECENT;
    d->recent[d->recent_at] = (Recent){(uint8_t)tag, walk ? SQUAD_WALKED : SQUAD_QUEUED, d->owner, now};
    if (!tracing) return;
    if (walk) d->walk_from = foe_distance(d), rt_log("squad choice: pc %d tag %d walks in for slot %d (art %d) from %.1f m", d->row, tag, slot, art, (double)d->walk_from);
    else if (act == SQUAD_ACT_ART) rt_log("squad choice: pc %d tag %d %s slot %d (art %d)", d->row, tag, fired ? "starts" : "queues", slot, art);
    else rt_log("squad choice: pc %d tag %d queues act %d", d->row, tag, act);
}

static void queue(Cpu *c, Drive *d, int act, int slot, int art, int tag, int walk, uint64_t now) {
    d->again = is_current(d, act, slot);
    squad_ai_queue(c, d->ai, act, (uint32_t)slot, act == SQUAD_ACT_ART ? 90 : 0, 0);
    queued(d, act, slot, art, tag, walk, 0, now);
}

static int is_queued(const Drive *d) {
    return !d->fired && (int)rd32(d->ai + SQUAD_AI_QUEUED) == d->act && (d->act != SQUAD_ACT_ART || (int)rd32(d->ai + SQUAD_AI_QUEUED_SLOT) == d->slot);
}

// Ours no longer. Out of the queue too, so that it does not start under a later answer; one the game has begun plays on.
static void drop_act(Drive *d) {
    if (d->pend && is_queued(d)) *(volatile uint32_t *)(uintptr_t)(d->ai + SQUAD_AI_QUEUED) = 0;
    d->pend = d->walk = 0, d->named = 0;
}

// The player's command or the game's own: before ours. (One in the queue of an AI that is held starts nothing.)
static int goes_first(const Drive *d) {
    if (route_of(d) != CONTROL_AI) return 0;
    const uint32_t queued = rd32(d->ai + SQUAD_AI_QUEUED);
    return (queued == SQUAD_ACT_OVERDRIVE || queued == SQUAD_ACT_REVIVE) && !(d->pend && is_queued(d));
}

static int gains(Drive *d, int current, uint64_t now) {
    const float at = foe_distance(d);
    if (at < 0) return 0;
    if (!current) return d->walk_gain_ns = now, now - d->pend_ns < WAIT_NS && now - d->walk_ns < WALK_MAX_NS;   // another act plays out first
    if (at < d->walk_dist - 0.5f) d->walk_dist = at, d->walk_gain_ns = now;
    return now - d->walk_gain_ns < WALK_GAIN_NS && now - d->walk_ns < WALK_MAX_NS;
}

// Every battle step while an act of ours waits. 1: it still does, and nothing else may be asked.
static int waiting(Cpu *c, Drive *d, uint64_t now) {
    const int art = d->act == SQUAD_ACT_ART;
    // used: the art's recharge began, or it is the current act and the queue moved on (a walk is the current act from its
    // first step, so there only the recharge counts). An act stays the current one after it, so for the same one again another act
    // in the queue means that that one took its place
    const int spent = art && squad_ai_recast(d->actor, d->art) == 0;
    if (d->fired && !spent && now - d->pend_ns < FIRED_NS) return 1;
    const int current = !d->fired && is_current(d, d->act, d->slot), in_queue = is_queued(d);
    if (spent || (current && !in_queue && !d->walk && !(d->again && rd32(d->ai + SQUAD_AI_QUEUED)))) {
        d->used++;
        if (art) squad_position_used(d->ai, d->art);
        if (!d->walk) d->recent[d->recent_at].outcome = SQUAD_USED;
        if (tracing)
            rt_log("squad choice: pc %d tag %d used: act %d slot %d %s (%.2f s after; %d used, %d thrown)", d->row, d->tag, d->act, d->slot, spent ? "is recharging" : "is the current act",
                   secs(now - d->pend_ns), d->used, d->thrown);
        d->next_ns = now + ASK_NS;
        return drop_act(d), 0;   // (the walk's own use may leave the same art queued)
    }
    if (d->walk && target_of(d) != d->walk_foe) {
        if (!d->bound) d->walk_foe = target_of(d), d->walk_dist = 1e9f, d->walk_gain_ns = d->pend_ns = now;   // to its own target, and that is another one now
        else if (!held(c, d) || d->foe != d->walk_foe || !squad_ai_set_target(c, d->actor, d->walk_foe)) return drop_act(d), 0;
    }
    if (d->walk ? (current || in_queue) && gains(d, current, now) : in_queue && now - d->pend_ns < WAIT_NS) {
        if (d->foe) d->lease_ns = now + LEASE_NS;
        if (!d->part) d->aim_ns = now;
        else if (now - d->aim_ns > ASK_NS) aim(c, d, ORDER_PART_BREAK, now);   // (the part may be gone by now)
        if (art) squad_position_keep(d->ai, d->actor, d->art, d->walk);   // from there it closes in along that side
        return !d->walk;
    }
    if (d->walk) {
        int art_in[SQUAD_SLOTS];
        uint32_t why[SQUAD_SLOTS];
        squad_ai_palette(c, d->actor, art_in, why);
        const uint32_t no = why[d->slot];
        const uint32_t act = rd32(d->ai + SQUAD_AI_ACT);
        const int displaced = !current && !in_queue && (goes_first(d) || act == SQUAD_ACT_OVERDRIVE || act == SQUAD_ACT_REVIVE || act == SQUAD_ACT_ART);
        if (!displaced) {   // (after another act it may just go on)
            d->walk_rest_ns = now + WALK_REST_NS;
            if (no == SQUAD_OUT_OF_REACH) {
                if (d->steer_foe != d->walk_foe) d->steer_rest_ns = 0;   // (that was the other foe's)
                d->steer_foe = d->walk_foe;
            }
        }
        if (tracing)
            rt_log("squad choice: pc %d tag %d gave up walking in: %.1f to %.1f m, %.1f m at best, in %.2f s, objections %#x", d->row, d->tag, (double)d->walk_from,
                   (double)foe_distance(d), (double)d->walk_dist, secs(now - d->pend_ns), no);
    } else {
        d->thrown++, d->recent[d->recent_at].outcome = SQUAD_THROWN;
        if (tracing)
            rt_log("squad choice: pc %d tag %d thrown away (act %u slot %u, queue %u)", d->row, d->tag, rd32(d->ai + SQUAD_AI_ACT), rd32(d->ai + SQUAD_AI_ACT_SLOT),
                   rd32(d->ai + SQUAD_AI_QUEUED));
    }
    d->next_ns = now + ASK_NS;
    return drop_act(d), 0;
}

static int zeros(const uint8_t *p, size_t n) {
    while (n && !p[n - 1]) n--;
    return !n;
}

// The order names this foe, and it stands.
static int names(const SquadFight *f, const SquadOrder *o, uint32_t foe) {
    return o->foe >= 0 && o->foe < (int)f->foes && f->foe[o->foe].handle == foe && !(f->foe[o->foe].flags & FOE_DOWN);
}

// Walking to that foe gained nothing a moment ago.
static int resting(const Drive *d, uint32_t on, uint64_t now) { return now < (d->steer_foe && d->steer_foe == on ? d->steer_rest_ns : d->walk_rest_ns); }

// 1: the art may go off from where the member is; 0: it waits for its side, at the foe its order names (0: the target, whichever it is).
static int side_ready(Drive *d, int art, uint32_t foe) {
    if (squad_position_ask(d->ai, d->actor, art, 0)) return 1;
    d->sided = 1;
    if (foe) d->side = foe;
    return 0;
}

// ---- Orders. 1: carried out, the question is settled; 0: the next order.
static int carry_art(Cpu *c, Drive *d, int tp, SquadSelf *s, const SquadOrder *o, uint32_t foe, uint64_t now) {
    int ready = 0;
    for (int i = 0; i < SQUAD_SLOTS; i++)   // (the game takes a TP art below its cost and drops it)
        if (o->slots >> i & 1 && s->slot[i].art && s->slot[i].charge && (!s->slot[i].tp || tp >= s->slot[i].tp)) ready |= 1 << i;
    const uint32_t was = target_of(d), was_foe = d->foe;
    const int was_tag = d->hold_tag, was_seen = d->seen, away = foe && foe != was;
    const int busy_with = d->walk || d->far_slot >= 0 || (d->side && d->side != (foe ? foe : was));   // on its way somewhere for an order above
    for (int i = 0; i < SQUAD_SLOTS && away && busy_with; i++) ready &= ~(!!s->slot[i].side << i);   // so it can't go round another foe
    if (!ready && (!foe || d->foe != foe)) return 0;   // nothing to go to another foe for; on the one it is kept on it stays
    const int steers = route_of(d) == CONTROL_PALETTE;   // the player does: no walk and no side to go to, and the palette's own check decides
    const int walks = !steers && !busy_with && !resting(d, foe ? foe : was, now);   // the first art out of reach is walked in for
    if (away)   // turning to a foe and back resets what the member aims at: not again so soon where nothing can come of it
        for (int k = 0; k < SQUAD_FOES; k++) {
            const Tried *q = &d->tried[k];
            if (q->foe != foe || now - q->ns > TRIED_NS) continue;
            int hope = 0;
            for (int i = 0; i < SQUAD_SLOTS; i++) hope |= ready >> i & 1 && (!q->no[i] || (q->no[i] == SQUAD_OUT_OF_REACH && walks));
            if (!hope) return 0;
        }
    if (foe && !keep_on(c, d, foe, o->tag, now)) return 0;
    if (ready && d->read_for != target_of(d)) {   // the question was about the foe before
        int art_in[SQUAD_SLOTS];
        uint32_t why[SQUAD_SLOTS];
        squad_ai_palette(c, d->actor, art_in, why);
        for (int i = 0; i < SQUAD_SLOTS; i++) s->slot[i].objections = (uint16_t)why[i];
        d->read_for = target_of(d), d->refused = 0;
    }
    int stays = 0;
    for (int slot = 0; slot < SQUAD_SLOTS; slot++) {
        const SquadSlot *q = &s->slot[slot];
        if (!(ready >> slot & 1)) continue;
        if (steers) {
            if (d->refused >> slot & 1) continue;
            if (squad_control_fire(c, slot)) return queued(d, SQUAD_ACT_ART, slot, q->art, o->tag, 0, 1, now), 1;
            s->slot[slot].objections |= SQUAD_STATE, d->refused |= (uint8_t)(1 << slot);
            continue;
        }
        const int far = q->objections == SQUAD_OUT_OF_REACH && walks && d->far_slot < 0;
        // it waited for its side a moment ago, and what stands in the way passes: it still does
        if (q->objections && !far && foe && foe == was && foe == d->side_was && q->side && !(q->objections & ~(SQUAD_ART_RUNNING | SQUAD_STATE | SQUAD_OUT_OF_REACH))) d->side = foe, stays = 1;
        if (q->objections && !far) continue;   // (an art that can't go off, and that nothing is going to walk in for, moves nobody)
        if (!(away && far) && !side_ready(d, q->art, foe)) { stays = 1; continue; }   // it waits for its side
        if (far) {   // approach goes there, unless another art of this order can go off from here
            d->far_slot = slot, d->far_art = q->art, d->far_tag = o->tag, d->far_part = o->part, d->far_foe = foe, d->far_side = away;
            continue;
        }
        squad_position_queued(d->ai, d->actor, q->art);
        return queue(c, d, SQUAD_ACT_ART, slot, q->art, o->tag, 0, now), d->named = foe, 1;
    }
    if (stays || !foe) return 0;
    if (was_foe == foe) {   // kept there between two uses, but not where the walk came to nothing: the orders below may have a foe in reach
        if (ready && resting(d, foe, now)) d->hold_tag = was_tag, d->seen = was_seen;
        return 0;
    }
    if (away) {   // nothing to do there now: back
        Tried *q = d->tried;   // its own place, else the oldest
        for (int k = 0; k < SQUAD_FOES && q->foe != foe; k++)
            if (d->tried[k].foe == foe || d->tried[k].ns < q->ns) q = &d->tried[k];
        q->foe = foe, q->ns = now;
        for (int i = 0; i < SQUAD_SLOTS; i++) q->no[i] = s->slot[i].objections;
        if (!squad_ai_set_target(c, d->actor, was)) return 0;
    }
    d->foe = was_foe, d->hold_tag = was_tag, d->seen = was_seen;
    return 0;
}

static int carry(Cpu *c, Drive *d, const SquadFight *f, SquadSelf *s, const SquadOrder *o, uint64_t now) {
    if (!o->tag || o->part > ORDER_PART_BREAK || !zeros(o->zero, sizeof o->zero)) return 0;   // a chooser may answer anything
    const int any = o->foe == -1 || o->kind == ORDER_REVIVE || o->kind == ORDER_OVERDRIVE;   // (these two have no foe)
    if (!any && (o->foe < 0 || o->foe >= (int)f->foes || f->foe[o->foe].flags & FOE_DOWN)) return 0;
    const uint32_t foe = any ? 0 : f->foe[o->foe].handle;
    const int tp = f->mate[s->me].tp, ai = route_of(d) == CONTROL_AI;   // while the player steers their character, only arts go out
    switch (o->kind) {
    case ORDER_ART: return carry_art(c, d, tp, s, o, foe, now);
    case ORDER_STAND:
        if (!ai) return 0;
        if (foe && (foe != target_of(d) || (foe == d->foe && !keep_on(c, d, foe, o->tag, now)))) return 0;   // (only the foe it is on has a side to go to)
        for (int i = 0; i < SQUAD_SLOTS; i++)
            if (o->slots >> i & 1 && s->slot[i].art) squad_position_ask(d->ai, d->actor, s->slot[i].art, 1), d->sided |= s->slot[i].side != 0;
        return 0;
    case ORDER_REVIVE:
        if (!ai || (int)rd32(d->ai + SQUAD_AI_RESCUE) < 0 || tp < FULL_TP || rd32(d->ai + SQUAD_AI_ACT) == SQUAD_ACT_REVIVE) return 0;   // (one plays out already)
        return queue(c, d, SQUAD_ACT_REVIVE, 0, 0, o->tag, 0, now), 1;
    case ORDER_OVERDRIVE:   // (its own look at the TP: the game's check alone has let an act through that came to nothing)
        if (!ai || tp < FULL_TP || rd32(d->ai + SQUAD_AI_ACT) == SQUAD_ACT_OVERDRIVE || !squad_ai_overdrive_ready(c, d->actor)) return 0;
        return queue(c, d, SQUAD_ACT_OVERDRIVE, 0, 0, o->tag, 0, now), 1;
    case ORDER_HOLD:
        // the first that stands counts: a later one would only pull them back and forth. An art's own foe goes first, on the way there and while the art waits for its side, also when that order is below this one
        if (foe && !d->holds && !((d->walk || d->steer_tag) && d->bound && d->bound != foe) && (!d->side || d->side == foe) && (!d->side_was || d->side_was == foe)) d->holds = keep_on(c, d, foe, o->tag, now);
        return 0;
    case ORDER_ATTACK: return !foe || d->side || keep_on(c, d, foe, o->tag, now) || d->cmd_wait || players_foe(d);
    case ORDER_GAME: case ORDER_GAME_NO_TP:
        if (foe && !d->side) keep_on(c, d, foe, o->tag, now);
        return d->game = o->kind, 1;
    }
    return 0;
}

static void straight_in(Drive *d, int tag) {   // 0: not, or no longer
    if (!tag && d->steer_tag && !d->sided) squad_position_drop(d->ai);   // (an art's side has taken its place)
    d->steer_tag = tag;
}

// The order the member walks in for now.
static int walks_for(const Drive *d, const SquadFight *f, const SquadOrder *o) {
    if (!d->walk || o->kind != ORDER_ART || o->tag != d->tag || !(o->slots >> d->slot & 1)) return 0;
    return d->bound ? names(f, o, d->bound) : o->foe == -1;
}

// No order above it could act: the art that only lacks reach. The engine's own walk first; at a foe
// where that gave up, straight in through the mover until the art can go off, 2 s without gain or 40 s at most.
static void approach(Cpu *c, Drive *d, uint64_t now) {
    const uint32_t on = d->far_foe ? d->far_foe : target_of(d);
    if (d->far_slot < 0 || (d->far_foe && !keep_on(c, d, on, d->far_tag, now)) || (d->far_side && !side_ready(d, d->far_art, d->far_foe))) { straight_in(d, 0); return; }
    d->bound = d->far_foe;
    d->walk_part = d->far_part;
    if (!d->steer_foe || d->steer_foe != on) {
        straight_in(d, 0);
        if (now < d->walk_rest_ns) return;
        squad_position_queued(d->ai, d->actor, d->far_art);
        queue(c, d, SQUAD_ACT_ART, d->far_slot, d->far_art, d->far_tag, 1, now);
        return;
    }
    const float at = foe_distance(d);
    if (now < d->steer_rest_ns || at < 0) { straight_in(d, 0); return; }
    if (!d->steer_tag) {
        d->steer_ns = d->steer_gain_ns = now, d->steer_dist = at;
        if (tracing)
            rt_log("squad choice: pc %d tag %d goes straight in for slot %d (art %d) from %.1f m", d->row, d->far_tag, d->far_slot, d->far_art, (double)at);
    }
    straight_in(d, d->far_tag);
    if (at < d->steer_dist - 0.5f) d->steer_dist = at, d->steer_gain_ns = now;
    if (now - d->steer_gain_ns <= STEER_GAIN_NS && now - d->steer_ns <= STEER_MAX_NS) { squad_position_reach(d->ai); return; }
    if (tracing) rt_log("squad choice: pc %d tag %d stops going straight in at %.1f m after %.1f s", d->row, d->far_tag, (double)at, secs(now - d->steer_ns));
    d->steer_rest_ns = now + STEER_REST_NS, straight_in(d, 0);
}

static void count(uint64_t t0, uint64_t t1, uint64_t t2, int request) {   // the question's start, its picture ready, its answer there
    const uint64_t t3 = kern_now_ns();
    cost.n++, cost.by_request += (uint64_t)request, cost.view_ns += t1 - t0, cost.choose_ns += t2 - t1, cost.carry_ns += t3 - t2;
    cost.over += t3 - t0 > 400000;   // (400 us: what 99 of 100 stay under on a Steam Deck)
    if (t3 - t0 > cost.max_ns) cost.max_ns = t3 - t0;
    if (!cost.last_ns) cost.last_ns = t0;
    if (t3 - cost.last_ns < 10000 * MS) return;
    rt_log("squad choice cost: %.1f s: %llu questions (%llu at the game's request), view mean %.1f us, choice mean %.2f us, orders mean %.1f us, longest %.1f us, %llu over 400 us",
           (double)(t3 - cost.last_ns) / 1e9, (unsigned long long)cost.n, (unsigned long long)cost.by_request, (double)cost.view_ns / (double)cost.n / 1e3,
           (double)cost.choose_ns / (double)cost.n / 1e3, (double)cost.carry_ns / (double)cost.n / 1e3, (double)cost.max_ns / 1e3, (unsigned long long)cost.over);
    memset(&cost, 0, sizeof cost);
    cost.last_ns = t3;
}

// What a member is told to do now, each time that changes: "3 art 14" is the order of tag 3, for the palette slots 0x14.
static void say_answer(const Drive *d, const SquadAnswer *a) {
    static char last[PLACES][400];
    static const char *const KIND[] = {"none", "art", "revive", "hold", "attack", "game", "game without TP", "stand", "overdrive"};
    char now[400] = "", *was = last[d - drives];
    int at = snprintf(now, sizeof now, "pc %d:", d->row);
    for (int i = 0; i < a->n && i < SQUAD_ORDERS && at < (int)sizeof now - 40; i++) {
        const SquadOrder *o = &a->order[i];
        at += snprintf(now + at, sizeof now - (size_t)at, "%s %d %s", i ? "," : "", o->tag, o->kind < sizeof KIND / sizeof *KIND ? KIND[o->kind] : "?");
        if (o->slots) at += snprintf(now + at, sizeof now - (size_t)at, " %x", o->slots);
        if (o->foe >= 0) at += snprintf(now + at, sizeof now - (size_t)at, " foe %d", o->foe);
    }
    if (strcmp(now, was)) rt_log("squad answer: %s %.3f s", now, secs(kern_now_ns())), snprintf(was, sizeof now, "%s", now);
}

void squad_choice_recent(SquadSelf *s, int who) {
    const Drive *d = &drives[s->me % PLACES];
    const uint64_t now = kern_now_ns();
    const int holds = who == d->owner;
    memset(s->recent, 0, sizeof s->recent);
    for (int i = 0, k = 0, n = d->recent_n < SQUAD_RECENT ? d->recent_n : SQUAD_RECENT; i < n; i++) {
        const Recent *r = &d->recent[(d->recent_n - 1 - i) % SQUAD_RECENT];
        const uint64_t age = (now - r->ns) / MS;
        if (r->owner == who) s->recent[k++] = (SquadRecent){r->tag, r->outcome, (uint16_t)(age > 65535 ? 65535 : age)};
    }
    s->hold_tag = holds ? (uint8_t)d->hold_tag : 0, s->hold_foe = holds ? (int8_t)d->hold_at : -1;
    s->walk_tag = holds && d->pend && d->walk ? (uint8_t)d->tag : 0, s->steer_tag = holds ? (uint8_t)d->steer_tag : 0;
}

// The player goes first with the character they control: an order that still waits comes out of the AI's queue.
static void take_back(void) {
    Drive *d = &drives[0];
    straight_in(d, 0), squad_position_drop(d->ai);
    if (!d->pend || d->fired || !(d->walk || is_queued(d))) return;   // under way: its end is seen as usual
    if (tracing) rt_log("squad choice: pc %d tag %d is taken back: the player goes first", d->row, d->tag);
    d->recent[d->recent_at].owner = 0;   // it never began: its mod isn't told
    drop_act(d);
}

// The player has their character back: nothing of ours keeps their target or where their hits land.
static void given_back(Drive *d) {
    if (d->steered && !squad_control_running()) d->steered = 0, d->aims = 0, let_go(d);
}

// One question. REQUEST: the game's AI wants to act now. WHO: only whether somebody still wants the player's character. 1: an act of ours was queued.
enum { STEP, REQUEST, WHO };
static int ask(Cpu *c, Drive *d, const SquadMember *m, int kind) {
    const int request = kind == REQUEST;
    SquadChooser *const fn = chooser_at(m->pos);
    static SquadFight f;   // the game thread's
    static SquadSelf s;
    static SquadAnswer a;
    const uint64_t now = kern_now_ns();
    if (!fn || busy || (kind != WHO && goes_first(d))) return 0;
    d->next_ns = now + ASK_NS;
    busy = 1;   // (the game code that the reads call must not come back here)
    memset(&s, 0, sizeof s), memset(&a, 0, sizeof a);
    if (!d->asked) squad_view_weapons(m, d->weapon);
    d->asked = 1;
    int took = 0;
    if (squad_view(c, m, d->weapon, &f, &s)) {
        const uint64_t t1 = counting ? kern_now_ns() : 0;
        s.hold_foe = -1, d->hold_at = -1;
        for (int i = 0; d->foe && i < f.foes; i++)
            if (f.foe[i].handle == d->foe) d->hold_at = i;
        int who = fn(&f, &s, &a);
        if (who > 0 && (!zeros(a.zero, sizeof a.zero) || a.part > ORDER_PART_BREAK || a.mine & ~(MINE_REVIVE | MINE_OVERDRIVE))) {
            static int said;
            if (!said++) rt_log("squad choice: an answer has values this game doesn't know (SquadAnswer: part, mine, zero): it counts as a pass");
            who = 0;
        }
        d->unheard = who < 0 ? d->unheard + (d->unheard < UNHEARD) : 0;
        if (d->unheard == UNHEARD && m->controlled && d->driven) who = 0;   // it may want to let go, and can't say so
        const int ok = who > 0;
        const uint64_t t2 = counting ? kern_now_ns() : 0;
        if (who < 0) {
            if (counting) count(now, t1, t2, request);
            return busy = 0;
        }
        if (who != d->owner) {   // another one's from here on: what the one before held is let go
            straight_in(d, 0), let_go(d), drop_act(d), d->side = 0, d->game = 0;
        }
        d->owner = (uint8_t)who;
        if (m->controlled) {
            if (!ok) squad_control_end(c, "nobody chooses"), given_back(d);   // in this very step
            if (kind == WHO || route_of(d) == CONTROL_WAIT) {   // nothing goes out
                d->driven = (uint8_t)ok, d->mine = a.mine;
                if (d->foe) d->lease_ns = now + LEASE_NS;
                if (kind != WHO) aim(c, d, ORDER_PART_AUTO, now);
                if (counting) count(now, t1, t2, request);
                return busy = 0;
            }
        }
        if (ok && tracing) say_answer(d, &a);
        d->driven = (uint8_t)ok, d->mine = a.mine, d->game = 0, d->far_slot = -1, d->seen = d->holds = 0, d->refused = 0, d->read_for = target_of(d);
        d->side_was = 0;
        for (int i = 0; ok && d->side && i < a.n && i < SQUAD_ORDERS; i++)   // (only while an order for an art there comes back)
            if (a.order[i].kind == ORDER_ART && names(&f, &a.order[i], d->side)) d->side_was = d->side;
        d->side = 0;
        d->costs_tp = 0;
        int sides = 0, acted = 0, part = ok ? a.part : ORDER_PART_AUTO;
        for (int i = 0; i < SQUAD_SLOTS; i++) sides |= a.uses >> i & 1 ? s.slot[i].side : 0, d->costs_tp |= (uint8_t)((s.slot[i].tp != 0) << i);
        squad_position_round(d->ai, sides);
        if (d->walk) {   // no order asks for that art at that foe any more: so ends the walk
            int still = 0;
            for (int i = 0; ok && i < a.n && i < SQUAD_ORDERS; i++) {
                const SquadOrder *o = &a.order[i];
                still |= o->kind == ORDER_ART && o->slots >> d->slot & 1 && (o->foe < 0 ? !d->bound : names(&f, o, d->walk_foe));
            }
            if (!still) drop_act(d);
        }
        int i = 0, walks = 0;
        for (; ok && i < a.n && i < SQUAD_ORDERS && !acted && !walks; i++) {
            if ((acted = carry(c, d, &f, &s, &a.order[i], now))) part = a.order[i].part;
            walks = !acted && (d->far_slot >= 0 || walks_for(d, &f, &a.order[i]));   // the orders below wait for it
        }
        const int ends = acted && a.order[i - 1].kind != ORDER_ART && a.order[i - 1].kind != ORDER_REVIVE && a.order[i - 1].kind != ORDER_OVERDRIVE;
        for (; (walks || acted) && !ends && d->foe && !d->seen && i < a.n && i < SQUAD_ORDERS; i++) {   // but a hold among them that stands goes on, also below an order that acts
            const SquadOrder *o = &a.order[i];
            if ((o->kind == ORDER_HOLD || o->tag == d->hold_tag) && names(&f, o, d->foe)) keep_on(c, d, d->foe, o->tag, now);
            if (o->kind == ORDER_ATTACK || o->kind == ORDER_GAME || o->kind == ORDER_GAME_NO_TP) break;
        }
        if (walks && request) d->next_ns = now;   // the next battle step sends it on its way
        if (acted && d->walk) drop_act(d);   // attacks only, or the game chooses
        took = acted && d->pend && !d->walk;
        if (acted || !ok) straight_in(d, 0);
        if (!request) {
            if (ok && !acted && !d->pend) approach(c, d, now);
            if (d->foe && !d->seen && !d->walk) let_go(d);
        }
        aim(c, d, ok && !acted && (d->walk || d->steer_tag) ? d->walk_part : part, now);   // it walks in for that order
        d->sided = 0;
        if (counting) count(now, t1, t2, request);
    } else {
        d->driven = 0;   // nothing to choose on: the game's own arts
    }
    busy = 0;
    return took;
}

// ---- The hooks (squad_ai.h)
static Drive *drive_of(const SquadMember *m) {
    if (!m || m->kind != SQUAD_ON_FOOT || m->pos >= PLACES || m->controlled != !m->pos) return NULL;
    if (!chooser_at(m->pos)) return NULL;
    if (coop_players_elsewhere(m->actor)) return NULL;   // co-op: another game's player or companion, theirs to choose for
    Drive *d = &drives[m->pos];
    if (d->ai != m->ai || d->actor != m->actor || d->row != m->row) {
        for (int i = 0; i < PLACES; i++)   // the place it had before
            if (drives[i].ai == m->ai) memset(&drives[i], 0, sizeof drives[i]);
        memset(d, 0, sizeof *d);
        d->ai = m->ai, d->actor = m->actor, d->row = m->row;
        d->next_ns = kern_now_ns() + ASK_NS - (uint64_t)((m->pos + 3) % PLACES) * 38 * MS;   // the members ask in different steps
    }
    if (m->fighting && !d->fighting) d->fighting = 1, d->asked = d->driven = 0;
    return d;
}

// The battle stood still since the last step or request, or there was none: a pause is no time to wait, and the next request asks afresh.
static void step(Drive *d, uint64_t now) {
    const uint64_t gap = d->step_ns ? now - d->step_ns : 0;
    d->step_ns = now;
    if (gap <= 250 * MS) return;
    uint64_t *const at[] = {&d->next_ns, &d->pend_ns, &d->walk_gain_ns, &d->walk_rest_ns, &d->lease_ns, &d->cmd_ns, &d->walk_ns, &d->steer_ns, &d->steer_gain_ns, &d->steer_rest_ns, &d->aim_ns};
    for (size_t i = 0; i < sizeof at / sizeof *at; i++) *at[i] += gap - 50 * MS;
    d->asked = 0;
}

// What is kept past the end of a fight: who it is, and what became of the orders.
static void end_fight(Drive *d) {
    if (d->pend && !d->walk) d->thrown++, d->recent[d->recent_at].outcome = SQUAD_THROWN;
    straight_in(d, 0), drop_act(d);
    Drive n = {.ai = d->ai, .actor = d->actor, .row = d->row, .owner = d->owner, .next_ns = d->next_ns, .step_ns = d->step_ns, .recent_n = d->recent_n, .used = d->used, .thrown = d->thrown};
    memcpy(n.recent, d->recent, sizeof n.recent);
    *d = n;
}

static void on_tick(Cpu *c, const SquadMember *m) {
    const int end = atomic_exchange(&ending, 0);
    if (end) {
        if (end & CHOOSE_PLAYER) squad_control_end(c, "nobody chooses");
        for (int i = 0; i < PLACES; i++)
            if (end & kind_at(i)) straight_in(&drives[i], 0), memset(&drives[i], 0, sizeof drives[i]);
        if (!anybody()) {
            squad_ai_active(follower, 0);
            if (anybody()) squad_ai_active(follower, 1);   // one came just now, on another thread
            return;
        }
    }
    Drive *d = drive_of(m);
    if (!d || (!m->fighting && !d->fighting)) return;
    const uint64_t now = kern_now_ns();
    step(d, now);
    if (d->steered && !squad_control_running()) end_fight(d), d->fighting = m->fighting;   // given back between two steps: that fight is over
    if (m->controlled) {
        squad_control_step(c, m, d->driven, d->game != 0, take_back);
        given_back(d);
        d->steered = (uint8_t)squad_control_running();
    }
    if (!m->fighting) { end_fight(d); return; }
    const uint32_t theirs = players_foe(d);
    if (theirs && d->foe != theirs) let_go(d);   // before a walk to another foe puts the target back
    if (theirs && d->pend && d->named && d->named != theirs) take_back();
    const int waits = (d->pend && waiting(c, d, now)) | goes_first(d);
    if ((waits && !m->controlled) || now < d->next_ns) return;   // (whether the player's character is still wanted is asked meanwhile)
    if (d->cmd_wait && !commanded(d, now)) d->cmd_wait = 0;
    const uint32_t stays = theirs ? theirs : held(c, d) ? d->foe : 0;
    if (stays && target_of(d) != stays && !goes_first(d)) squad_ai_set_target(c, d->actor, stays);   // (the engine itself moved it)
    ask(c, d, m, waits ? WHO : STEP);
}

static int reserve(Cpu *c, const SquadMember *m, int act, uint32_t arg) {
    Drive *d = busy || squad_control_queues() /* our own */ ? NULL : drive_of(m);
    if (!d || !m->fighting) return 0;
    step(d, kern_now_ns());   // the first request of a fight can come before its first step
    if (act == SQUAD_ACT_OVERDRIVE && !arg) return 0;   // the player's command (arg 80: following the leader into theirs): before all of ours
    if (m->controlled) {
        if (!squad_control_running()) return 0;   // the player plays them
        if (squad_control_keeps(act)) return 1;
    }
    const int waits = d->pend && is_queued(d);
    if (act != SQUAD_ACT_ART && act != SQUAD_ACT_OVERDRIVE && act != SQUAD_ACT_REVIVE) return waits;
    if (!d->pend && (!d->asked || (act == SQUAD_ACT_ART && kern_now_ns() >= d->next_ns)) && ask(c, d, m, REQUEST) && act == SQUAD_ACT_ART) return 1;
    if (!d->driven) return 0;
    if (act == SQUAD_ACT_OVERDRIVE) return (d->mine & MINE_OVERDRIVE) != 0;
    if (act == SQUAD_ACT_REVIVE) return !d->game && d->mine & MINE_REVIVE;
    if (waits || !d->game || (d->game == ORDER_GAME_NO_TP && arg < SQUAD_SLOTS && d->costs_tp >> arg & 1)) return 1;
    if (route_of(d) != CONTROL_PALETTE) return 0;
    return squad_control_fire(c, (int)arg), 1;   // the AI that chose it is held: through the palette, or it asks again
}

// The trace: what the game's own AI asks for in a fight (an art, Overdrive, a revive), and whether it goes through.
static int on_reserve(Cpu *c, const SquadMember *m, int act, uint32_t arg) {
    const int drop = reserve(c, m, act, arg);
    if (tracing && m && m->fighting && !busy && (act == SQUAD_ACT_ART || act == SQUAD_ACT_OVERDRIVE || act == SQUAD_ACT_REVIVE))
        rt_log("squad request: pc %d%s act %d slot %u %s %.3f s", m->row, m->kind == SQUAD_ON_FOOT ? "" : " (in a Skell)", act, arg, drop ? "is held back" : "goes through",
               secs(kern_now_ns()));
    return drop;
}

static int on_retarget(Cpu *c, const SquadMember *m) {
    Drive *d = drive_of(m);
    if (d) step(d, kern_now_ns());
    return d && (players_foe(d) || (m->controlled && squad_control_picking(c)) || held(c, d));
}

int squad_choice_drives(uint64_t ai) {
    for (int i = squad_control_running() ? 0 : 1; i < PLACES; i++)
        if (drives[i].ai == ai && chooser_at(i)) return !drives[i].asked ? 1 : drives[i].driven && !drives[i].game ? 2 : 0;
    return 0;
}

void squad_choose(SquadChooser *fn, int whom) {
    static const SquadFollower me = {.tick = on_tick, .reserve = on_reserve, .retarget = on_retarget, .part = on_part};
    if (follower < 0) {
        const char *v = TEST_HOOKS_ON() ? cfg_get("XCX_SQUAD_PERF") : NULL;
        counting = v && *v && strcmp(v, "0"), tracing = v && !strcmp(v, "2");
        squad_control_trace(tracing);
        follower = squad_ai_follow(&me);
    }
    int over = 0;
    for (int k = 0; k < 2; k++)
        if (whom & 1 << k && (atomic_exchange(&choosers[k], fn) || fn)) over |= 1 << k;
    if (over) atomic_fetch_or(&ending, over);
    if (fn) squad_ai_active(follower, 1);
}
