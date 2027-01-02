// Party AI Positioning for whoever picks a squad member's arts by itself (squad_exec.c): the member is walked to the back or the side of
// its foe before an art that does more from there (runtime/squad_position.c). Which arts those are the mod positioning says; with it off
// no art has a side. ai: the member's AI object, me: its actor. The game's thread.
#pragma once
#include <stdint.h>

enum { SQUAD_SIDE_BACK = 1, SQUAD_SIDE_SIDE = 2 };
int squad_position_side(int art);   // where the art (BTL_ArtsList row) wants its user: SQUAD_SIDE_*, 0 anywhere

void squad_position_round(uint64_t ai, int sides);   // a new round of asking begins. sides: SQUAD_SIDE_* of all the arts that may be picked
// May the art go now? 0: the member is on its way to that side (5 s of waiting at most, then 1). ahead: the art still recharges; the member goes there
// meanwhile and nothing waits. The first art of a round that waits wins. An answer holds for 0.4 s: ask again before that.
int squad_position_ask(uint64_t ai, uint64_t me, int art, int ahead);
void squad_position_queued(uint64_t ai, uint64_t me, int art);           // the art went into the queue: from its side or not
void squad_position_used(uint64_t ai, int art);                            // it went off, and waits anew next time
void squad_position_keep(uint64_t ai, uint64_t me, int art, int walks);  // each step while it waits there: the member keeps to that side
// Straight at the foe, whether it faces the member or not, also with the mod off. Ends 0.4 s after the last call, or with a drop.
void squad_position_reach(uint64_t ai);
void squad_position_drop(uint64_t ai);
