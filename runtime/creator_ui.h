// The character creator's UI object, for the creator hooks (docs/character-creator.md; the sites are in
// recomp/avatar_hair.py). Built in every build; only builds lifted with gen.py --avatar-hair-hook call it.
#pragma once
#include <stdint.h>
#include "cpu.h"

// Words of the creator's UI object.
#define CREATOR_UI_FACE 0x7c8   // u32: the base face the creator edits (0 to 6 male, 7 to 13 female), set by the record loader
#define CREATOR_UI_GRID 0x3f38  // u64: the Hair tab's grid widget
#define CREATOR_UI_GENDER 0x6d0 // u32: the avatar's gender word, 0 male, 1 female (the grid's hair items carry it as their flags)
#define CREATOR_UI_POSITION 0x70c  // u32: the worn hairstyle's position in the grid
#define CREATOR_UI_CATEGORY 0x708  // u32: the hair tab's category cursor (0 Style)
#define CREATOR_UI_FOCUS 0x758  // u32: 1 while the grid has the focus
#define CREATOR_UI_TAB 0x5fc    // u16: the tab on show (5 the Hair tab; 1 and 2 the gender and base selection)
#define CREATOR_UI_CATS 0x2918  // u64: the hair tab's category list widget
#define CREATOR_TAB_HAIR 5
// The category list holds a vector of its rows' items at +CREATOR_LIST_ITEMS: the first item, the end, the room's end.
#define CREATOR_LIST_ITEMS 0x498
#define CREATOR_ITEM_BYTES 36
#define CREATOR_ITEM_KIND 0xa   // u16 in an item: what the row is (6 Style, 7 Special, 8 Mustache, 9 Beard, 10 to 12 the colours)
#define CREATOR_KIND_STYLE 6
#define CREATOR_UI_CHAR 0x69b30 // u64: the creator's character holder; its model controller is [[holder+0x28]+0x7e8]
#define CREATOR_UI_STATE 0x68   // u32: one of these two while the "Discard current edits" question is on screen, else 0
#define CREATOR_UI_QUESTION 41
#define CREATOR_UI_QUESTION_EDIT 45   // the one that puts the avatar the creator opened with back
// The update runs every frame; this many frame_step_ticks() without it (or the record loader) mean the creator is gone.
#define CREATOR_UI_LIVE_TICKS 20
// The update does not run while the question is on screen; the creator counts as up that long, up to this many ticks.
#define CREATOR_UI_QUESTION_TICKS 7200

// Entry of the creator UI's per-frame update (main+0x768d50, the UI object in x0).
void creator_ui_tick(Cpu *c);
// Entry of the record loader (main+0x769ee0, the UI object in x0). The creator's constructor runs it before the first update.
void creator_ui_seen(uint64_t ui);
// The creator's UI object while the creator is up (its update or its record loader ran in the last few frames, or its
// "Discard current edits" question is on screen), else 0. The first call that finds the creator gone forgets the object:
// it stays 0 until creator_ui_seen() notes one again.
uint64_t creator_ui(void);
// The model controller of the creator's avatar (0: none yet), a new one after every change that builds the avatar again. ui:
// the object creator_ui() or a hook of the creator gave; the creator's own thread.
uint64_t creator_ui_ctl(uint64_t ui);
// The kind of the Hair tab's row under the list's cursor, 0 when there is none. The row's number does not say it: a list of
// 8 shows a window of 7 (runtime/creator_modify.c).
static inline uint32_t creator_ui_kind(uint64_t ui) {
    uint64_t w = LD64(ui + CREATOR_UI_CATS);
    if (!w) return 0;
    uint64_t b = LD64(w + CREATOR_LIST_ITEMS), e = LD64(w + CREATOR_LIST_ITEMS + 8), row = LD32(ui + CREATOR_UI_CATEGORY);
    if (e <= b || (e - b) % CREATOR_ITEM_BYTES || (row + 1) * CREATOR_ITEM_BYTES > e - b) return 0;
    return LD16(b + row * CREATOR_ITEM_BYTES + CREATOR_ITEM_KIND);
}
