// What a mod may read of the game (docs/mod-screens.md): a fixed list of facts about the party, the arts and the classes, and their names in
// the game's language, from the save in play (game_party.h) and the game's tables (game_tables.h). No mod can name an address or a table.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// The numbers are the ones mods are built with ("fact" in tools/data/mod_calls.json): add at the end, never renumber.
enum {
    FACT_PARTY, FACT_ROSTER,                  // the character at place row of the active party, of all who joined; FACT_NOBODY past the last
    FACT_PC_LEVEL, FACT_PC_HEARTS, FACT_PC_CLASS, FACT_PC_RANK,
    FACT_PC_WEAPON,                           // i: 0 ranged, 1 melee: the type worn
    FACT_PC_ART,                              // i: a place: the learned arts in the order of their rows, 0 past the last
    FACT_PC_ART_LEVEL,                        // i: an art: 0 not learned
    FACT_PC_PALETTE,                          // i: a slot, 0 to 7: its art, 0 for an empty one
    FACT_ART_KIND, FACT_ART_BUFF, FACT_ART_ELEMENT, FACT_ART_WEAPON, FACT_ART_TP_COST,
    FACT_ART_POWER, FACT_ART_RECHARGE,        // i: a level, 1 to 5; percent, and 1/30 s
    FACT_CLASS_TOP_RANK, FACT_CLASS_WEAPON,   // i: 0 ranged, 1 melee
    FACTS
};
#define FACT_NOBODY 0xffffffffu

// 0 for a row, a place or a fact there is none of, and for a character's while no save is in play (FACT_NOBODY for the first two).
uint32_t game_fact(uint32_t what, uint32_t row, uint32_t i);
// "pc.<row>", "art.<row>", "art.<row>.about", "art.<row>.range", "class.<row>": the game's own words, else NULL. Good until the thread's next call.
const char *game_fact_name(const char *name);
// The row in a name of that kind ("art.12" and "art"), -1 when it is none.
int game_fact_row(const char *name, const char *kind);

#ifdef __cplusplus
}
#endif
