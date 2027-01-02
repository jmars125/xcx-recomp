// The player character's pad, and a button held: see runtime/pad_step.h.
//
// main+0x2096b0 is called once a frame with the player character's pad: x2 -> the buttons held (the game's own bits), w3 the reasons they don't count
// for the character just now. MINUS opens the Tips on the map and shows the Overdrive guidance while the character is in Overdrive; else the game has no
// use for it in the field or in a fight. Any reason but a prompt means it isn't ours, and a hold that began there counts for nothing. Another button down (PLUS + MINUS is the F1 menu's) ends the hold too. A tap is left alone.
#include "cpu.h"
#include "pad_step.h"
#include "host.h"
#include "mod_events.h"

#define HOLD_NS 500000000ull

PadStep pad_step;
static void (*used_by)(Cpu *c);
static int begun;   // what is down at the first step for a user was pressed before
void pad_step_use(void (*after)(struct Cpu *c)) {
    if (!used_by) begun = 0;
    used_by = after;
}

static int minus_held(uint32_t held, uint32_t why, uint64_t now) {
    static uint64_t since, last;   // since: the hold began
    static int spent = 1;          // this hold is used up or never counted: MINUS has to come up first
    if (now - last > 1000000000ull) since = 0, spent = 1;   // the steps stopped for a while, as in a load
    last = now;
    if (!(held & PAD_MINUS)) return since = 0, spent = 0;
    if ((why & ~(uint32_t)PAD_PROMPT) || held != PAD_MINUS) spent = 1;
    if (spent) return 0;
    if (!since) since = now;
    if (now - since < HOLD_NS) return 0;
    return spent = 1;
}

void rt_pad_step(Cpu *c) {
    const int heard = mod_events_listened(MOD_EV_MINUS_HELD);
    if (!heard && !used_by) return;
    const uint32_t held = *(volatile uint32_t *)(uintptr_t)c->x[2] & PAD_BUTTONS, why = (uint32_t)c->x[3] & 0xff;
    // (in a menu the reader may stand still: a press there, or one it hadn't taken before, is nothing it should find later)
    pad_step.presses = begun && !(why & PAD_NOT_ARTS) ? pad_step.presses | (held & ~pad_step.held) : 0;
    pad_step.idle = 0, pad_step.why = why, pad_step.held = held, begun = used_by != NULL;
    if (heard && minus_held(held, why, kern_now_ns())) mod_event_fire(MOD_EV_MINUS_HELD, NULL, 0);
    if (used_by) used_by(c);
}
