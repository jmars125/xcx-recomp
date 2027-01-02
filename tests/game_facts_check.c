// runtime/game_facts.c with the reads of the save and the tables played here (tests/game_facts_test.py).
#include "../runtime/game_facts.c"
#include <stdio.h>
static int fails, save = 1;
#define WANT(ok) do { if (!(ok)) fails++, printf("line %d: %s\n", __LINE__, #ok); } while (0)
// The save: rows 0 and 11 in the party, 14 waits. As game_party.c, each answers 0 for a row or a place there is none of.
static int there(int pc) { return save && pc >= 0 && pc < GAME_PCS; }
int game_party_now(int out[GAME_PCS]) { return save ? out[0] = 0, out[1] = 11, 2 : 0; }
int game_party_roster(int out[GAME_PCS]) { return save ? out[0] = 0, out[1] = 11, out[2] = 14, 3 : 0; }
int game_pc_level(int pc) { return there(pc) ? 20 + pc : 0; }
int game_pc_hearts(int pc) { return there(pc) ? 3 : 0; }
int game_pc_class(int pc, int *rank) { if (rank) *rank = there(pc) ? 12 : 0; return there(pc) ? 7 : 0; }
int game_pc_weapon(int pc, int slot) { return !there(pc) ? 0 : slot == 0 ? 2 : slot == 1 ? 8 : 0; }
int game_pc_art_level(int pc, int art) { return there(pc) && art == 9 ? 4 : 0; }
int game_pc_art(int pc, int place) { return !there(pc) ? 0 : place == 0 ? 5 : place == 1 ? 9 : 0; }
int game_pc_palette(int pc, int slot) { return there(pc) && slot == 0 ? 9 : 0; }
int game_pc_own_name(int pc, char *out, size_t cap) { return there(pc) ? snprintf(out, cap, "P%d", pc) : 0; }
const char *game_pc_name(int pc) { return pc == 0 ? "default" : pc == 1 ? "one" : pc == 11 ? "eleven" : NULL; }
const GameArt *game_art(int art) {
    static const GameArt nine = {"Nine", "about nine", NULL, 1000, {10, 20, 30, 40, 50}, {60, 70, 80, 90, 100}, 30, 8, 2, 5, 50, 1};
    return art == 9 ? &nine : NULL;
}
const GameClass *game_class(int cls) {
    static const GameClass seven = {"Seven", 3, 15, {2, 8}, 1};
    return cls == 7 ? &seven : NULL;
}

static int named(const char *name, const char *is) {
    const char *s = game_fact_name(name);
    return is ? s && !strcmp(s, is) : !s;
}
int main(void) {
    // the numbers mods are built with
    WANT(FACT_PARTY == 0 && FACT_PC_LEVEL == 2 && FACT_PC_PALETTE == 9 && FACT_ART_KIND == 10 && FACT_ART_RECHARGE == 16 && FACT_CLASS_WEAPON == 18 && FACTS == 19);
    WANT(game_fact(FACT_PARTY, 0, 0) == 0 && game_fact(FACT_PARTY, 1, 0) == 11 && game_fact(FACT_PARTY, 2, 0) == FACT_NOBODY && game_fact(FACT_PARTY, ~0u, 0) == FACT_NOBODY);
    WANT(game_fact(FACT_ROSTER, 2, 0) == 14 && game_fact(FACT_ROSTER, 3, 0) == FACT_NOBODY);
    WANT(game_fact(FACT_PC_LEVEL, 11, 0) == 31 && game_fact(FACT_PC_HEARTS, 11, 0) == 3 && game_fact(FACT_PC_CLASS, 11, 0) == 7 && game_fact(FACT_PC_RANK, 11, 0) == 12);
    WANT(game_fact(FACT_PC_WEAPON, 0, 1) == 8 && !game_fact(FACT_PC_WEAPON, 0, 2) && !game_fact(FACT_PC_WEAPON, 0, ~0u));
    WANT(game_fact(FACT_PC_ART, 0, 1) == 9 && !game_fact(FACT_PC_ART, 0, 2) && !game_fact(FACT_PC_ART, 0, ~0u));
    WANT(game_fact(FACT_PC_ART_LEVEL, 0, 9) == 4 && !game_fact(FACT_PC_ART_LEVEL, 0, 256) && !game_fact(FACT_PC_ART_LEVEL, 0, ~0u));
    WANT(game_fact(FACT_PC_PALETTE, 0, 0) == 9 && !game_fact(FACT_PC_PALETTE, 0, 7) && !game_fact(FACT_PC_PALETTE, 0, 8));
    WANT(game_fact(FACT_ART_KIND, 9, 0) == 2 && game_fact(FACT_ART_BUFF, 9, 0) == 30 && game_fact(FACT_ART_ELEMENT, 9, 0) == 5 && game_fact(FACT_ART_WEAPON, 9, 0) == 8);
    WANT(game_fact(FACT_ART_TP_COST, 9, 0) == 1000 && !game_fact(FACT_ART_TP_COST, 8, 0));
    WANT(!game_fact(FACT_ART_POWER, 9, 0) && game_fact(FACT_ART_POWER, 9, 1) == 10 && game_fact(FACT_ART_RECHARGE, 9, 5) == 100 && !game_fact(FACT_ART_RECHARGE, 9, 6));
    WANT(game_fact(FACT_CLASS_TOP_RANK, 7, 0) == 15 && !game_fact(FACT_CLASS_TOP_RANK, 8, 0) && game_fact(FACT_CLASS_WEAPON, 7, 1) == 8 && !game_fact(FACT_CLASS_WEAPON, 7, 2));
    // rows and facts there are none of; a number that would only fit after a cut is one of them
    for (uint32_t what = FACT_PC_LEVEL; what < FACTS; what++)
        WANT(!game_fact(what, 0x10000, 1) && !game_fact(what, 0x10009, 1) && !game_fact(what, ~0u, 1) && !game_fact(what, GAME_PCS, 0) && !game_fact(what, 9, 0x10001));
    WANT(!game_fact(FACTS, 0, 0) && !game_fact(~0u, 0, 0));

    // the player's own name is the save's, the others' are the table's
    WANT(named("pc.0", "P0") && named("pc.1", "one") && named("pc.11", "eleven") && named("pc.23", NULL));
    WANT(named("pc.", NULL) && named("pc", NULL) && named("pc.1x", NULL) && named("pc.-1", NULL) && named("", NULL));
    WANT(named("art.9", "Nine") && named("art.8", NULL) && named("art.9.about", "about nine") && named("art.9.range", "") && named("art.8.about", NULL) && named("art.9.other", NULL));
    WANT(named("art.99999999999999", NULL) && named("class.7", "Seven") && named("class.8", NULL) && named("class.7.about", NULL) && named("heading", NULL) && named("arts.9", NULL));
    WANT(game_fact_row("art.12", "art") == 12 && game_fact_row("art.12.about", "art") == -1 && game_fact_row("", "art") == -1);
    // the title screen: the tables answer, the save does not
    save = 0;
    WANT(game_fact(FACT_PARTY, 0, 0) == FACT_NOBODY && game_fact(FACT_ROSTER, 0, 0) == FACT_NOBODY && !game_fact(FACT_PC_CLASS, 0, 0) && !game_fact(FACT_PC_WEAPON, 0, 0));
    WANT(game_fact(FACT_ART_KIND, 9, 0) == 2 && named("pc.0", "default") && named("pc.11", "eleven"));
    return fails != 0;
}
