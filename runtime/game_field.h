// What features that draw on the field or count what happens there share (game_field.c): whether the game's own screens
// hide the field's HUD, whether a notice of the game's is up at the top left, and the game's report of each defeat.
#ifndef GAME_FIELD_H
#define GAME_FIELD_H
#include <stdint.h>
#include "cpu.h"
#ifdef __cplusplus
extern "C" {
#endif
int field_hud_away(void);    // the game's map, main menu, a cutscene or a movie is up: what we draw on the field hides too
int field_notice_up(void);   // the game shows a notice of its own at the top left
const char *field_hud_why(uint32_t mode, uint32_t event, int movie);   // the first one's rule on its own, for the tests
#ifdef __cplusplus
}
#endif
#endif
