// Extra hairstyles in the character creator's list (docs/character-creator.md; the game side is recomp/avatar_hair.py).
#pragma once
#include <stdint.h>
#include "cpu.h"

// Called at the entry of the creator's list builder with the base face the list is built for.
void avatar_hair_face(uint64_t self, uint64_t face);
uint64_t avatar_hair_items(uint64_t ui, uint64_t index);
void avatar_hair_setcursor(Cpu *c);
void avatar_hair_picked(uint64_t ui, uint32_t row);   // after the pick handler stores the cursor position: the picked row is worn now
int avatar_hair_hige(Cpu *c);
int avatar_hair_tick(Cpu *c);
int avatar_hair_modify_ui(char lines[48][72], int *open, int *sel);
int avatar_hair_modify_open(void);   // the Modify window is open (the Mustache and Beard numbers stay away while it covers their grid)   // the window of the Modify row (runtime/ui/menu.cpp draws it)
int avatar_hair_listbar(float *pos, float *len);
int avatar_hair_dialog(void);
uint64_t avatar_hair_cats(uint64_t ui, uint64_t cursor);   // after the hair tab's category list is built: adds the Modify row, returns the cursor for the list widget
void avatar_hair_listlay(Cpu *c, uint64_t ui);   // after the list widget's layout call: the 8-row layouts and the 8th pane (runtime/creator_layout.c)
void avatar_hair_listfree(Cpu *c);              // entry of the list widget's destructor
int avatar_hair_row8(void);   // 1 while the category list shows all 8 rows (no scroll bar)
int avatar_hair_text(Cpu *c);
// 1 once the creator hooks have run (the text setter's, from the title screen on) and the Modify row is on: the category
// list's layout is then served with its 8th row (runtime/creator_layout.c).
int avatar_hair_layout_wanted(void);
void avatar_hair_ibind(Cpu *c, uint64_t self, uint64_t elem);
void avatar_hair_pose(uint64_t wrap, uint64_t chr);

// Called at the entry of the AvtChrID reader (x0 = the row handle). 1 when the row is an extra of the current face: x0 is then the
// face, as if the row belonged to it, and the reader must return at once; 0 leaves the reader to run.
int avatar_hair_avt(Cpu *c);

// The builder's icon answer: an IconID of 0 (a hairstyle with no icon) becomes a placeholder icon.
uint64_t avatar_hair_icon(uint64_t icon);
int avatar_hair_iconid(Cpu *c);

// The story characters' hairstyles have no icon of their own, so each listed story row gets a slot of a spare cell of the icon sheets: the IconID reader answers a slot's icon id, the
// cell lookup (main+0x546aec, called from avatar_beard_iconno) turns it into a virtual sprite index (0 when id is not a slot's), and two hooks in the sprite pane's draw
// (main+0xa2aff4) keep that index from being clamped or running the layout's sprite table over and write the slot's texture coordinates (runtime/avatar_hair.c).
uint32_t avatar_hair_story_cell(uint32_t id);
uint64_t avatar_hair_sprite_index(uint64_t idx);
void avatar_hair_sprite_uv(uint64_t rec, uint64_t pane);

// Painted icons (runtime/vk_texture.c calls these). avatar_icon_patch is called for every level of every uploaded texture right
// after its block-linear deswizzle (dst: rows block rows of rb bytes). On a hair icon sheet it paints the story rows' slots, the
// marks and the preset numbers; the result is the overlay generation plus 1 at level 0 of a sheet, else 0. avatar_icon_gen
// changes when the marks do, and a texture painted with an older one is uploaded again.
uint32_t avatar_icon_patch(uint32_t w, uint32_t h, int bpb, int bw, unsigned level, uint8_t *dst, uint32_t rb, uint32_t rows);
void avatar_icon_changed(void);    // something painted on the sheet changed: the sheet is uploaded again at its next use
int avatar_hair_worn_cell(void);   // the cell of the worn hairstyle's icon on the sheet, -1 when unknown
uint32_t avatar_icon_gen(void);

