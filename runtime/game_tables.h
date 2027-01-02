// What the game's tables say of its arts, classes, characters and weapons, and their words in the game's language: from the player's own copy
// at run time, the changes of mods included; nothing of it is in our files. Nothing until the game has read its tables; the first
// one asked for after that reads them, once a run (two files); from then on a look-up. Any thread, but the first asks wait for the reading. Good
// for the run.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name, *about, *range;   // NULL: none
    int tp_cost, power[5], recharge[5]; // by level from 1; the power in percent, the recharge in 1/30 s
    uint16_t buff;                      // the status it puts on (a row of BTL_BuffList)
    uint8_t weapon;                     // the type it needs: 1 to 6 and 13 ranged, 7 to 12 melee, others of a class. 0: the game has no such art
    uint8_t kind;                       // 1 melee, 2 ranged, 3 debuff, 5 buff or healing, 6 aura, healing ones too (there is no 4)
    uint8_t element;
    int16_t cell;                       // its picture in the sheet icon_arts_inner, 12 a row; -1 none
    uint8_t ring;                       // the one of its weapon in icon_arts_base: 0 melee, 1 ranged, 2 a class's
} GameArt;
typedef struct {
    const char *name;
    int16_t cell;                       // its emblem in the sheet icon_class, 9 a row; -1 none
    uint8_t top_rank, weapon[2];        // the types it wears: ranged, melee
    uint8_t there;
} GameClass;

const GameArt *game_art(int art);       // a row of BTL_ArtsList; NULL: none
const GameClass *game_class(int cls);   // a row of CHR_ClassInfo; NULL: none
const char *game_pc_name(int pc);       // a row of DEF_PcList; for 0 the game's own word for the player's character; NULL: none
int game_weapon_type(int weapon);       // a row of WPN_PcList; 0: none
// The player's portrait: the cell of a hairstyle (ITM_AvatarHairList) in the sheet icon_face_avatar, 16 a row, and a color (CLR_List) with its
// strength, 128 whole. 0: none.
int game_face(int hair, int color, int *cell, uint8_t rgba[4]);
// Text i of all that were read, NULL past the last, and another number once they were read: for a font's characters.
const char *game_tables_text(int i);
uint32_t game_tables_version(void);

#ifdef __cplusplus
}
#endif
