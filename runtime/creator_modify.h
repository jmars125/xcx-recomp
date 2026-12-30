// The Modify row of the character creator's Hair tab and the window behind it, where the player changes a hairstyle's size,
// place and tilt (docs/character-creator.md, "The Modify window"; the sites are in recomp/avatar_hair.py).
// Only the 2.0.0 game's hooks call it. Everything here runs on the creator's own thread.
#pragma once
#include <stdint.h>
#include "cpu.h"

// Kinds of our rows in the category list (creator_ui.h CREATOR_ITEM_KIND). The game's are 6 to 12; its grid builder hides
// the grid for any other.
#define CREATOR_KIND_MODIFY 0x40   // the Modify row
#define CREATOR_KIND_VALUE 0x41    // the window's rows: Size, Left / right, Up / down, Back / forward, Tilt, then Reset
#define CREATOR_KIND_RESET 0x46
#define CREATOR_KIND_BLANK 0x4f    // the window's first row, which the slider covers

// The game starts (main.c): asks for the 8-row list (creator_layout.h) while a mod has AVATAR_HAIR_FEATURE on, when this
// build has the creator's hooks. The Modify row follows the same feature, as the creator that is up opened with it.
void creator_modify_init(void);
// Entry of the creator UI's constructor (main+0x767eb0): a new visit.
void creator_modify_new(void);
// Entry of the creator UI's per-frame update (main+0x768d50, UI in x0): keeps the slider on the row under the cursor.
void creator_modify_tick(Cpu *c);
// Entry of the update's event handler (main+0x76a230, UI in x0): takes the buttons that open, use and close the window out of
// the list of events, and moves the 7-row window over a list of 8.
void creator_modify_events(Cpu *c);
// After the Hair tab's category list is built (main+0x76dd54, UI in x27, the cursor's row in w1): adds the Modify row. The
// row to put the cursor on.
uint64_t creator_modify_rows(uint64_t ui, uint64_t cursor);
// After that list is laid out (main+0x76dd5c, UI in x27): shows the row a list of 8 leaves out.
void creator_modify_laid(Cpu *c, uint64_t ui);
// Entry of the list widget's destructor (main+0x5ad3f0, widget in x0).
void creator_modify_list_gone(Cpu *c);
// In the list's row drawer after it set the row's text (main+0x5ad6a0; the row's item and its pane's handle):
// our rows get their own text.
void creator_modify_label(Cpu *c, uint64_t item, uint64_t pane);
// In the same drawer, the kind the row's picture goes by (main+0x5ad784): one without a picture for the window's rows.
static inline uint64_t creator_modify_picture(uint64_t kind) {
    return kind > CREATOR_KIND_MODIFY && kind <= CREATOR_KIND_BLANK ? 0xc : kind;   // 0xc: "Roots & Tips Color", which has none
}
// The player answered Yes to one of the creator's two "discard" questions (main+0x772158, main+0x772950): the hairstyles
// changed in this visit get the values they had before it.
void creator_modify_discard(void);
