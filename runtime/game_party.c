// The characters of the save in play (game_party.h), as the game data object holds them. Checked against the game's own Party pages. Layout:
// - The characters: 23 entries of 0x7F8 bytes from object + 0xF8, entry k the row k of DEF_PcList (0 the player's own). An entry starts with
//   the character's name (UTF-8, ended by a 0).
//   +0x50 u16 the hairstyle (ITM_AvatarHairList), +0x62 u16 the hair's color (CLR_List): of the player's own only
//   +0x7A u16 level; +0x80 and +0xB4 the weapons worn, ranged and melee: 13 bits of the first u16 are the row of WPN_PcList
//   +0x2F0 u32 the class in use, +0x2F4 u16 its rank; +0x2F8 the palette, 8 x u16: art level << 8 | art, 0 or 0xFFFF an empty slot
//   +0x5B0 a byte an art: its level, 0 not learned; +0x7B0 u16 affinity, 1000 a heart; +0x7F4 u8, mask 4: joined
// - The active party: from object + 0x1B5DC PARTY_SLOTS places of 8 bytes, a u8 kind (0 an empty place, 1 the player's own, 2 a character of the
//   story, 3 a hired avatar) and a u8 row. A hired avatar's row is its place among the hired, no row of the table: left out.
#include "game_party.h"
#include "game_tables.h"
#include "host.h"
#include <stdint.h>
#include <string.h>

#define GAME_DATA_PTR (0x7000000000ull + 0x1DC1408ull)
enum { CHARACTERS = 0xF8, CHARACTER = 0x7F8, PARTY = 0x1B5DC, KIND_OWN = 1, KIND_STORY = 2, JOINED = 4, HEART = 1000, HEARTS = 5,
       C_HAIR = 0x50, C_HAIR_COLOR = 0x62, C_LEVEL = 0x7A, C_WEAPONS = 0x80, WEAPON = 0x34, C_CLASS = 0x2F0, C_RANK = 0x2F4, C_PALETTE = 0x2F8,
       C_ARTS = 0x5B0, C_AFFINITY = 0x7B0, C_STATE = 0x7F4, NAME = 64 };

// While a save loads the object first holds a new game's values, so nothing is read until the world is up.
static uint64_t object(void) { return rt_world_loaded() ? LD64(GAME_DATA_PTR) : 0; }
static uint64_t entry(int pc) {
    const uint64_t o = pc >= 0 && pc < GAME_PCS ? object() : 0;
    return o ? o + CHARACTERS + (uint64_t)pc * CHARACTER : 0;
}

int game_party_now(int out[GAME_PCS]) {
    const uint64_t o = object();
    int n = 0;
    for (int i = 0; o && i < PARTY_SLOTS; i++) {
        const unsigned id = LD16(o + PARTY + 8 * (uint64_t)i), kind = id & 0xFF;
        if ((kind == KIND_OWN || kind == KIND_STORY) && (id >> 8) < GAME_PCS) out[n++] = (int)(id >> 8);
    }
    return n;
}

int game_party_roster(int out[GAME_PCS]) {
    int n = 0;
    for (int pc = 0; pc < GAME_PCS; pc++) {
        const uint64_t e = entry(pc);
        if (e && (!pc || LD8(e + C_STATE) & JOINED)) out[n++] = pc;
    }
    return n;
}

int game_pc_level(int pc) {
    const uint64_t e = entry(pc);
    return e ? LD16(e + C_LEVEL) : 0;
}

int game_pc_hearts(int pc) {
    const uint64_t e = pc ? entry(pc) : 0;   // affinity is what the others feel for the player's own character
    const int v = e ? LD16(e + C_AFFINITY) / HEART : 0;
    return v < HEARTS ? v : HEARTS;
}

int game_pc_class(int pc, int *rank) {
    const uint64_t e = entry(pc);
    if (rank) *rank = e ? LD16(e + C_RANK) : 0;
    return e ? (int)LD32(e + C_CLASS) : 0;
}

int game_pc_weapon(int pc, int slot) {
    const uint64_t e = slot == 0 || slot == 1 ? entry(pc) : 0;
    if (!e) return 0;
    const int type = game_weapon_type(LD16(e + C_WEAPONS + WEAPON * (uint64_t)slot) & 0x1FFF);
    const GameClass *own = type ? NULL : game_class((int)LD32(e + C_CLASS));   // one the tables don't have counts as the class's own
    return type ? type : own ? own->weapon[slot] : 0;
}

int game_pc_art_level(int pc, int art) {
    const uint64_t e = art > 0 && art < GAME_ARTS ? entry(pc) : 0;
    return e ? LD8(e + C_ARTS + (uint64_t)art) : 0;
}

int game_pc_art(int pc, int place) {
    const uint64_t e = place >= 0 ? entry(pc) : 0;
    for (int art = 1; e && art < GAME_ARTS; art++)
        if (LD8(e + C_ARTS + (uint64_t)art) && !place--) return art;
    return 0;
}

int game_pc_palette(int pc, int slot) {
    const uint64_t e = slot >= 0 && slot < GAME_PALETTE ? entry(pc) : 0;
    const unsigned v = e ? LD16(e + C_PALETTE + 2 * (uint64_t)slot) : 0;
    return v == 0xFFFF ? 0 : (int)(v & 0xFF);
}

int game_pc_own_name(int pc, char *out, size_t cap) {
    const uint64_t e = entry(pc);
    size_t n = 0;
    for (uint8_t b; e && n < NAME && (b = LD8(e + n)); n++) {
        if (n + 1 >= cap || b < 0x20) return 0;   // no text: not the layout above
        out[n] = (char)b;
    }
    if (!n || n == NAME) return 0;
    out[n] = 0;
    return (int)n;
}

int game_avatar_looks(int *hair, int *color) {
    const uint64_t e = entry(0);
    *hair = e ? LD16(e + C_HAIR) : 0, *color = e ? LD16(e + C_HAIR_COLOR) : 0;
    return *hair > 0;
}
