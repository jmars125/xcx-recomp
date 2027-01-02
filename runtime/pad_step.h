// The player character's pad as the game itself last read it, once a frame in the field and in a fight (runtime/pad_step.c, the site in
// recomp/squad_ai.py). Nothing is done while no feature uses it and no mod hears "minus.held". XCX DE 2.0.0 only; the game's thread.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { PAD_A = 4, PAD_L = 0x10, PAD_R = 0x20, PAD_MINUS = 0x100, PAD_BUTTONS = 0xffff /* above: the sticks as directions */ };   // the game's own bits
// Why the pad isn't the character's just now: 4 the main menu, 8 Battle Commands, 0xf the map; PROMPT: a Soul Challenge, with arts still allowed.
enum { PAD_COMMANDS = 8, PAD_NOT_ARTS = 0xc, PAD_PROMPT = 0x20 };

typedef struct {
    uint32_t held, why;
    uint32_t presses;   // gone down since the reader last took them; none while a menu has the pad
    int idle;           // counted up by the reader, 0 at each step: the game has stopped reading the pad when it grows
} PadStep;
extern PadStep pad_step;
// Called at the end of each step while it is set, and leaves the game's registers as they were; NULL: nobody. mod_event_fire's "minus.held" needs none.
void pad_step_use(void (*after)(struct Cpu *c));

#ifdef __cplusplus
}
#endif
