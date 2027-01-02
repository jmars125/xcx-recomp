// The character the player controls, driven by a chooser of the squad's (squad_exec.h). The game keeps an AI object for that character too, only held.
// While a chooser wants the character, they are in a fight and the weapon is drawn, that AI is let go, and it is held again the moment one of these ends. The player always comes first: the
// stick takes the controls back until it is let go; meanwhile the chooser's arts start through the palette, as a press of A does. An art the player
// asks for goes before any order, a foe the player picks stays the target. On foot only, never a Skell. The game's thread.
#pragma once
#include "squad_ai.h"
#ifdef __cplusplus
extern "C" {
#endif

// Every battle step of the controlled character. who: the chooser that wants them (squad_exec.h), 0 nobody. game_picks: its last answer leaves the
// art to the game's AI. cancel: takes an order that still waits out of the AI's queue, called when the player goes first.
void squad_control_step(struct Cpu *c, const SquadMember *m, int who, int game_picks, void (*cancel)(void));
void squad_control_end(struct Cpu *c, const char *why);   // now, whoever holds them
void squad_control_trace(int on);   // a test: who has them, and what comes of the player's presses, in the log
int squad_control_running(void);

// How an order goes out now. AI: through the AI's queue, as for the squad. PALETTE: squad_control_fire. WAIT: not at all.
enum { CONTROL_WAIT, CONTROL_AI, CONTROL_PALETTE };
int squad_control_route(void);
int squad_control_fire(struct Cpu *c, int slot);   // 1: the art was started
int squad_control_queues(void);                    // its own request is on its way: nobody holds it back
int squad_control_keeps(int act);                  // the AI's own request would take the place of an art or a pick the player waits for
int squad_control_picking(struct Cpu *c);          // the player is picking another foe, and the one they have still stands: nobody else changes it
uint32_t squad_control_foe(void);                  // the foe the player picked, 0 none

#ifdef __cplusplus
}
#endif
