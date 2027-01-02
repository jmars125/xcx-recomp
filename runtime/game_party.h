// The characters of the save in play: who joined, who is in the party, their level, class, weapons, arts and palette. Read from the game
// data object when asked, never written. No game calls: any thread. A character is a row of the game's own table (DEF_PcList), 0 the player's.
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { GAME_PCS = 23, GAME_ARTS = 256, GAME_PALETTE = 8 };

// All of these: 0 for a row there is none of, and while no save is in play.
int game_party_now(int out[GAME_PCS]);          // the active party in its order, hired avatars left out: how many
int game_party_roster(int out[GAME_PCS]);       // all who joined, in the order of the rows
int game_pc_level(int pc);
int game_pc_hearts(int pc);                     // of affinity, 0 to 5; none for the player's own
int game_pc_class(int pc, int *rank);           // the class in use (a row of CHR_ClassInfo)
int game_pc_weapon(int pc, int slot);           // the type of the one worn: slot 0 ranged, 1 melee
int game_pc_art_level(int pc, int art);         // 0: not learned
int game_pc_art(int pc, int place);             // the learned art at that place in the order of the rows
int game_pc_palette(int pc, int slot);          // the art in a slot
int game_pc_own_name(int pc, char *out, size_t cap);   // as the save has it: for the player's own character, the name they chose
int game_avatar_looks(int *hair, int *color);   // the player's hairstyle and the color of the hair (game_tables.h, game_face)

#ifdef __cplusplus
}
#endif
