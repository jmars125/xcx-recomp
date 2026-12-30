// Bigger Item Stacks, the mod stack-size (its folder: docs/mod-folders.md): on, the bag holds 255 of one item, off, the game's 99.
// XCX_STACK_SIZE in the environment overrides the switch: 255 is on, original is off.
// The save keeps the game's own layout: a count has 8 bits there, which is why 255 is the most.
// The hooks (recomp/stack_size.py) sit at the two places the bag compares a count with 99, "is there room" and "add one",
// and hand that compare a count on the same side of 99 as the real one is of 255. Off, they hand it
// the count itself. The quantity box (selling, and the Material Market) has sums of its own, see below.
//
// It covers the kinds that stack as supplies: materials, collectibles, data probes, precious resources and battle
// items. Important Items (type 29) keep the game's 99. A stack of more than 99 keeps what it has when the mod
// is off; the game only takes no more of it, as it does at 99.
#include "stack_size.h"
#include "host.h"
#include "mod_switch.h"
#include <string.h>

extern const char rt_game_name[];

int rt_stack_size_available(void) {   // the build the hooks are for
    static int is = -1;
    if (is < 0) is = !strcmp(rt_game_name, "2.0.0");
    return is;
}

static uint32_t most_now(void) {   // any thread: the game asks for the bag and the lists
    static ModSwitch mod = {.feature = "stack-size", .env = "XCX_STACK_SIZE", .on_words = "255"};
    return mod_switch_on(&mod) ? STACK_SIZE_MAX : STACK_SIZE_GAME;
}

// The Material Market takes the tickets for the whole amount at Trade and adds the copies one at a time afterwards. The mod
// can be turned off in between, or while the quantity box is open: copies already paid for still go in, up to what the
// save can hold, so no ticket is lost. The box never sells more than fits (stack_size_box_most when it opened).
static int adding_paid;
void stack_size_trade(int adding) { __atomic_store_n(&adding_paid, adding, __ATOMIC_RELAXED); }

uint32_t stack_size_of(uint32_t type) {
    if (type == STACK_SIZE_MATERIAL && __atomic_load_n(&adding_paid, __ATOMIC_RELAXED)) return STACK_SIZE_MAX;
    int covered = (type >= 25 && type <= 28) || type == 30 || type == 31;
    return covered && rt_stack_size_available() ? most_now() : STACK_SIZE_GAME;
}

uint32_t stack_size_seen(uint32_t type, uint32_t count) {
    uint32_t most = stack_size_of(type);
    if (most == STACK_SIZE_GAME) return count;
    return count < most ? 0 : STACK_SIZE_GAME;   // below 99: room for one more; 99: full
}

uint32_t stack_size_most(uint32_t type, uint32_t limit) {   // a list's own limit field: 99 where items stack, 1 for gear
    return limit == STACK_SIZE_GAME ? stack_size_of(type) : limit;
}

// The quantity box. The Material Market works out its room as 99 less what is held. With more than 99 held (also with
// the mod off, in a save made with it on) that is below zero, and the game would take the purchase: so the most is
// never less than what is held.
uint32_t stack_size_box_most(uint32_t held) {
    uint32_t most = stack_size_of(STACK_SIZE_MATERIAL);
    return held > most ? held : most;
}

uint32_t stack_size_box_held(uint32_t held) {   // after a purchase: 99 = full, the next amount is 0
    return held < stack_size_of(STACK_SIZE_MATERIAL) ? 0 : STACK_SIZE_GAME;
}

// Up or down in a column (1 or 10) changes that digit alone, 9 to 0 and back. With a box that goes past 99 the tens go on
// into the hundreds instead, which have no column of their own. next: the game's answer, the amount over the column. The
// other modes (Miranium) have a column for every digit and are left alone. Below one or past the most, the game goes on
// to its own answer: the end first, then around.
uint32_t stack_size_box_step(uint32_t mode, uint32_t amount, uint32_t column, uint32_t most, int down, uint32_t next) {
    if ((mode != 0 && mode != 3) || column != 10 || most <= 99 || most > STACK_SIZE_MAX) return next;
    return down ? amount / 10 - 1 : amount / 10 + 1;
}
