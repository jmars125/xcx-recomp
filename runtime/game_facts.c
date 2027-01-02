// The facts and names a mod may read (game_facts.h).
#include "game_facts.h"
#include "game_party.h"
#include "game_tables.h"
#include <string.h>

static uint32_t place(int (*list)(int out[GAME_PCS]), uint32_t i) {
    int rows[GAME_PCS];
    const int n = list(rows);
    return i < (uint32_t)n ? (uint32_t)rows[i] : FACT_NOBODY;
}

static uint32_t of_pc(uint32_t what, int pc, int i) {
    int rank;
    switch (what) {
    case FACT_PC_LEVEL: return (uint32_t)game_pc_level(pc);
    case FACT_PC_HEARTS: return (uint32_t)game_pc_hearts(pc);
    case FACT_PC_CLASS: return (uint32_t)game_pc_class(pc, NULL);
    case FACT_PC_RANK: return game_pc_class(pc, &rank), (uint32_t)rank;
    case FACT_PC_WEAPON: return (uint32_t)game_pc_weapon(pc, i);
    case FACT_PC_ART: return (uint32_t)game_pc_art(pc, i);
    case FACT_PC_ART_LEVEL: return (uint32_t)game_pc_art_level(pc, i);
    default: return (uint32_t)game_pc_palette(pc, i);
    }
}

static uint32_t of_art(uint32_t what, const GameArt *a, int i) {
    switch (what) {
    case FACT_ART_KIND: return a->kind;
    case FACT_ART_BUFF: return a->buff;
    case FACT_ART_ELEMENT: return a->element;
    case FACT_ART_WEAPON: return a->weapon;
    case FACT_ART_TP_COST: return (uint32_t)a->tp_cost;
    default: return i >= 1 && i <= 5 ? (uint32_t)(what == FACT_ART_POWER ? a->power : a->recharge)[i - 1] : 0;
    }
}

uint32_t game_fact(uint32_t what, uint32_t row, uint32_t i) {
    if (what == FACT_PARTY) return place(game_party_now, row);
    if (what == FACT_ROSTER) return place(game_party_roster, row);
    if (what >= FACTS || row > 0xffff || i > 0xffff) return 0;
    if (what < FACT_ART_KIND) return of_pc(what, (int)row, (int)i);
    if (what < FACT_CLASS_TOP_RANK) {
        const GameArt *a = game_art((int)row);
        return a ? of_art(what, a, (int)i) : 0;
    }
    const GameClass *c = game_class((int)row);
    return !c ? 0 : what == FACT_CLASS_TOP_RANK ? c->top_rank : i < 2 ? c->weapon[i] : 0;
}

// The row after "<kind>." and what follows it; NULL when the name is not of that kind.
static const char *row_in(const char *name, const char *kind, int *row) {
    const size_t n = strlen(kind);
    if (strncmp(name, kind, n) || name[n] != '.') return NULL;
    const char *s = name + n + 1;
    int v = 0, digits = 0;
    for (; *s >= '0' && *s <= '9' && digits < 5; s++, digits++) v = v * 10 + *s - '0';
    return *row = v, digits ? s : NULL;
}

int game_fact_row(const char *name, const char *kind) {
    int row;
    const char *rest = row_in(name, kind, &row);
    return rest && !*rest ? row : -1;
}

const char *game_fact_name(const char *name) {
    static _Thread_local char own[64];
    int row = game_fact_row(name, "pc");
    const char *rest;
    // the save has a name for each, in the language it was begun in: right for the player's own character, whose name they chose; the
    // others go by the game's table, as in its own menus
    if (row >= 0) return !row && game_pc_own_name(0, own, sizeof own) ? own : game_pc_name(row);
    if ((row = game_fact_row(name, "class")) >= 0) {
        const GameClass *c = game_class(row);
        return c ? c->name : NULL;
    }
    if (!(rest = row_in(name, "art", &row))) return NULL;
    const GameArt *a = game_art(row);
    if (!a) return NULL;   // the text keeps its braces
    if (!*rest) return a->name;
    // an art without a line of its own has an empty one
    return !strcmp(rest, ".about") ? a->about ? a->about : "" : !strcmp(rest, ".range") ? a->range ? a->range : "" : NULL;
}
