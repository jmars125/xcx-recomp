// The Modify row of the character creator's Hair tab and the window behind it (creator_modify.h; docs/character-creator.md,
// "The Modify window").
//
// Everything on screen is the game's own: the row is one more item of the tab's category list, the window is the same list
// with items of ours (the first left empty), and the value under the cursor is shown by the Size tab's slider, which the
// game draws over the list's first row. Up and Down stay with the game; the event hook takes A, B, Left and Right while the
// window is open. The values are the player's own fit of the hairstyle (creator_fit.h): each step is kept at once and
// runtime/avatar_hair.c shows it on the avatar at the next update.
//
// The list widget holds 7 rows. A face with facial hair rows has 7 without ours, so its list of 8 is a window of 7 that
// moves by one row, and the row it leaves out is drawn into the 8th pane of our copy of the layout (creator_layout.h).
#include "creator_modify.h"
#include <stdlib.h>
#include <string.h>
#include "avatar_hair.h"
#include "creator_fit.h"
#include "creator_layout.h"
#include "creator_ui.h"
#include "host.h"
#include "mod_state.h"
#include "romfs_mods.h"
#include "test_hooks.h"
#include "ui_text.h"

#define MAIN_BASE 0x7000000000ull
#define F_LIST_BUILD (MAIN_BASE + 0x76d7b0)    // (ui): the Hair tab's category list
#define F_LIST_LAY (MAIN_BASE + 0x5ad99c)      // (widget, cursor): lays the list's items out and draws them
#define F_LIST_REDRAW (MAIN_BASE + 0x5f0f50)   // (widget)
#define F_LIST_CURSOR (MAIN_BASE + 0x5f17f0)   // (widget, row, 0)
#define F_ROW_DRAW (MAIN_BASE + 0x5ad610)      // (widget, row, cursor's row)
#define F_ROW_INIT (MAIN_BASE + 0x5a82d0)      // (row data, handle of the picture's part)
#define F_GRID_BUILD (MAIN_BASE + 0x76dd90)    // (ui, kind): the grid of a kind, or none
#define F_PANE_FIND (MAIN_BASE + 0x55f050)     // (handle, name; x8 = the handle to fill): a pane by name
#define F_PANE_CHILD (MAIN_BASE + 0x55f1bc)    // (handle, name): a child node
#define F_PANE_LABEL (MAIN_BASE + 0x55f8d4)    // (handle, name): plays a frame label
#define F_PANE_TEXT (MAIN_BASE + 0x55f448)     // (handle, name of the text pane, UTF-8 text)
#define F_HANDLE_MAKE (MAIN_BASE + 0x55ee9c)   // (handle to fill, node, 0, 0)
#define F_HANDLE_DROP (MAIN_BASE + 0x55f03c)   // (handle)
#define F_BAR (MAIN_BASE + 0x5adc50)           // (slider; s0 = 0 to 1)
#define F_NUMBER (MAIN_BASE + 0x5adca0)        // (slider, number)
#define F_ANIM_RESET (MAIN_BASE + 0x637784)    // (panel, 0)
#define F_ANIM_OPEN (MAIN_BASE + 0x637a04)     // (panel)
#define F_ANIM_CLOSE (MAIN_BASE + 0x637a64)    // (panel)
#define F_SOUND (MAIN_BASE + 0x40bc48)         // (sound manager, id, 0)
#define SOUND_READY (MAIN_BASE + 0x1d57590)    // u64: where the byte is that says the sound manager is made
#define SOUND_MANAGER (MAIN_BASE + 0x1d57598)  // u64: the sound manager
#define OPENED_CALL (MAIN_BASE + 0x1c75850)    // what a panel calls when its opening animation ends, and its closing one
#define CLOSED_CALL (MAIN_BASE + 0x1c75880)
#define S_TEXT_PANE (MAIN_BASE + 0x177780a)    // the names the row drawer looks a row's parts up by
#define S_ROW_CHILD (MAIN_BASE + 0x17e70e1)
#define S_ROW_PART (MAIN_BASE + 0x17d5f62)

// Words of the creator's UI object beside creator_ui.h's.
#define UI_EVENTS 0x30        // u64: the first of the update's events (u32 each), then (+8) their end
#define UI_SLIDER 0x2050      // u64: the Size tab's slider
#define UI_SOUND_CURSOR 0x610 // u32 each: the ids of the creator's sounds
#define UI_SOUND_OK 0x614
#define UI_SOUND_NO 0x618
#define UI_SOUND_BACK 0x61c
#define UI_SOUND_SLIDER 0x62c
#define STATE_TAB_ENTERED 0xb // CREATOR_UI_STATE while the Hair tab opens

// The events, one word per press, a second code for the four directions.
#define EV_B 0x2u
#define EV_A 0x4u
#define EV_X 0x8u
#define EV_L 0x10u
#define EV_R 0x20u
#define EV_VIEW 0x400u        // the left stick clicked: View Model
#define EV_UP(e) ((e) == 0x1000u || (e) == 0x1000000u)
#define EV_RIGHT(e) ((e) == 0x2000u || (e) == 0x2000000u)
#define EV_DOWN(e) ((e) == 0x4000u || (e) == 0x4000000u)
#define EV_LEFT(e) ((e) == 0x8000u || (e) == 0x8000000u)

// The list widget.
#define LIST_CURSOR 0xc         // u32
#define LIST_BUTTONS 0x1c0      // 7 buttons of 56 bytes
#define BUTTON_ENABLED 0x35     // u8: the cursor skips a button with 0 here; a redraw may set it again
#define LIST_LAYOUT 0x4c0       // the layout's handle
#define LIST_ROW8 0x948         // u64: where row data 7 would be, past the widget's 7
#define ROWS 7
#define ITEM CREATOR_ITEM_BYTES
#define ITEM_SWATCH 0x20        // u8: 1 for a colour instead of a picture

// The slider's panel, as main+0x76c5c0 opens and closes it.
#define PANEL_MADE 0x8          // u64
#define PANEL_UP 0x19           // u8
#define PANEL_DONE 0x1a         // u8
#define PANEL_TIME 0x20         // u64
#define PANEL_CALL 0x28         // u64: the call at the animation's end, kept at PANEL_CALL_BODY
#define PANEL_CALL_BODY 0x30

// ---- calling the game from a hook

typedef struct { uint64_t x[31]; __uint128_t v[32]; } Regs;
static void regs_keep(Cpu *c, Regs *r) { memcpy(r->x, c->x, sizeof r->x), memcpy(r->v, c->v, sizeof r->v); }
static void regs_back(Cpu *c, const Regs *r) { memcpy(c->x, r->x, sizeof r->x), memcpy(c->v, r->v, sizeof r->v); }

// Memory the game can read, made at the first use: names and texts, handles, the 8th row's items and row data.
static uint64_t scratch;
#define AT_NAME 0x0
#define AT_LABEL 0x100
#define AT_HANDLES 0x200
#define AT_TEXT 0x240
#define TEXT_BYTES 0xc0
#define AT_ITEMS 0x300
#define AT_ROW_DATA 0x500
#define ROW_DATA_BYTES 0x90
#define ROW_DATA_SELF 0x88      // u64: the row data's own address while it is made
#define SCRATCH_BYTES 0x600

static int scratch_made(void) {
    if (!scratch) scratch = (uint64_t)(uintptr_t)mem_kernel_alloc(SCRATCH_BYTES, 16);
    return scratch != 0;
}

static uint64_t name_put(uint64_t at, const char *s) {   // the game's fixed string: the characters, their count at +0x80
    uint64_t n = strlen(s);
    memcpy((void *)(uintptr_t)(scratch + at), s, n + 1);
    ST32(scratch + at + 0x80, (uint32_t)n);
    return scratch + at;
}

static void sound(Cpu *c, uint64_t ui, uint32_t which) {
    uint32_t id = LD32(ui + which);
    if (id && LD8(LD64(SOUND_READY)) & 1) rt_call(c, F_SOUND, 3, LD64(SOUND_MANAGER), (uint64_t)id, 0ull);
}

// ---- the values

enum { V_SIZE, V_SIDE, V_UP, V_FORWARD, V_TILT, VALUES };
#define MIDDLE 50   // the slider's number (0 to 100) of the unchanged hairstyle
#define MM_PER_STEP 2
_Static_assert(CREATOR_FIT_SIZE_MIN == 100 - MIDDLE && CREATOR_FIT_SIZE_MAX == 100 + MIDDLE && CREATOR_FIT_TILT_MAX == MIDDLE &&
               CREATOR_FIT_SHIFT_MAX == MIDDLE * MM_PER_STEP, "the slider's ends are the values' limits");

static int number_of(const CreatorFit *v, int which) {
    switch (which) {
    case V_SIZE: return v->size - 100 + MIDDLE;
    case V_SIDE: return v->x / MM_PER_STEP + MIDDLE;
    case V_UP: return v->y / MM_PER_STEP + MIDDLE;
    case V_FORWARD: return v->z / MM_PER_STEP + MIDDLE;
    case V_TILT: return v->tilt + MIDDLE;
    default: return MIDDLE;   // Reset shows what it gives
    }
}

static void number_set(CreatorFit *v, int which, int number) {
    int d = number - MIDDLE;
    switch (which) {
    case V_SIZE: v->size = (int16_t)(100 + d); break;
    case V_SIDE: v->x = (int16_t)(d * MM_PER_STEP); break;
    case V_UP: v->y = (int16_t)(d * MM_PER_STEP); break;
    case V_FORWARD: v->z = (int16_t)(d * MM_PER_STEP); break;
    case V_TILT: v->tilt = (int16_t)d; break;
    }
}

// What each hairstyle changed in this visit had before it.
typedef struct { uint32_t face, item; CreatorFit v; } Before;
static Before *before;
static int befores, before_cap;

static int before_note(uint32_t face, uint32_t item, const CreatorFit *v) {   // 0: no memory, so the change is refused
    for (int i = 0; i < befores; i++)
        if (before[i].face == face && before[i].item == item) return 1;
    if (befores == before_cap) {
        Before *more = realloc(before, sizeof *before * (size_t)(before_cap + 32));
        if (!more) return 0;
        before = more, before_cap += 32;
    }
    before[befores++] = (Before){face, item, *v};
    return 1;
}

static int value_put(uint32_t face, uint32_t item, const CreatorFit *was, CreatorFit v) {
    return before_note(face, item, was) && creator_fit_put(face, item, v);
}

void creator_modify_discard(void) {
    for (int i = 0; i < befores; i++) creator_fit_put(before[i].face, before[i].item, before[i].v);
    if (befores) rt_log("creator modify: edits discarded: %d hairstyle(s) have the values from before", befores);
    befores = 0;
}

// ---- the category list with the Modify row

static struct {
    int offset;               // the first item a list of 8 shows: 0 or 1
    int eight;                // the list has 8 items
    int modify;               // the list has a Modify row
    uint8_t left_out[ITEM];   // the item of 8 that the 7 rows leave out
    int no_pane;              // the layout has no 8th row after all: a list of 8 goes without Modify
    int told;                 // this visit's log line on a missing Modify row is out
} list;
static uint64_t row8_widget;  // the list widget the 8th row's data was made for, 0: none

static struct {
    int open;
    uint32_t face, item;      // the hairstyle it changes
    uint32_t row;             // the row the slider shows
    uint32_t back;            // the Modify row's place in the tab's own list
} window;
static int slider_up;         // we opened the slider

static int mod_on(void) { return mod_state_feature(AVATAR_HAIR_FEATURE, NULL, 0); }

void creator_modify_init(void) {
    if (avatar_beard_hooks_built()) creator_layout_want_when(mod_on);
}

void creator_modify_new(void) {
    befores = 0;
    window.open = slider_up = 0;
    list.offset = list.eight = list.no_pane = list.told = list.modify = 0;
}

static void item_put(uint8_t *it, uint16_t kind) {
    uint16_t message = 0x5f5;   // any message will do ("Style" here): the drawer writes it, creator_modify_label replaces it
    memcpy(it, &message, 2);
    memcpy(it + CREATOR_ITEM_KIND, &kind, 2);
}

uint64_t creator_modify_rows(uint64_t ui, uint64_t cursor) {
    list.eight = list.modify = 0;
    window.open = 0;
    uint64_t w = LD64(ui + CREATOR_UI_CATS);
    if (!w || LD32(ui + CREATOR_UI_FACE) >= CREATOR_FIT_FACES || !avatar_hair_fit_on() || !avatar_hair_all_rows()) return cursor;
    uint64_t b = LD64(w + CREATOR_LIST_ITEMS), e = LD64(w + CREATOR_LIST_ITEMS + 8), cap = LD64(w + CREATOR_LIST_ITEMS + 16);
    if (e <= b || (e - b) % ITEM || (e - b) / ITEM > ROWS) return cursor;
    uint32_t n = (uint32_t)((e - b) / ITEM);
    int ours = creator_layout_file(CREATOR_LAYOUT_KEY, NULL, 0);
    if (!ours || cap < b + ROWS * ITEM || (n == ROWS && list.no_pane)) {
        if (!list.told) rt_log("creator modify: no Modify row: %s", !ours ? "a mod has the list's layout, or our copy of it could not be made" : "the list has no room for it");
        list.told = 1;
        return cursor;
    }
    uint8_t items[ROWS + 1][ITEM];
    memcpy(items, (void *)(uintptr_t)b, (size_t)(e - b));
    // The row shows the worn hairstyle's picture, as the Style row does.
    uint32_t style = 0;
    for (uint32_t i = 0; i < n; i++)
        if (LD16(b + i * ITEM + CREATOR_ITEM_KIND) == CREATOR_KIND_STYLE) style = i;
    memcpy(items[n], items[style], ITEM);
    item_put(items[n], CREATOR_KIND_MODIFY);
    if (n < ROWS) {
        memcpy((void *)(uintptr_t)e, items[n], ITEM);
        ST64(w + CREATOR_LIST_ITEMS + 8, e + ITEM);
        list.offset = 0, list.modify = 1;
        return cursor;
    }
    if (LD32(ui + CREATOR_UI_STATE) == STATE_TAB_ENTERED) list.offset = 0;
    memcpy((void *)(uintptr_t)b, items[list.offset], ROWS * ITEM);
    memcpy(list.left_out, items[list.offset ? 0 : ROWS], ITEM);
    list.eight = list.modify = 1;
    return cursor;
}

// The 8th row's data, made from its pane as main+0x5ad2d0 makes the others'.
static int row8_make(Cpu *c, uint64_t w) {
    uint64_t pane = scratch + AT_HANDLES, child = pane + 0x10, part = pane + 0x20, data = scratch + AT_ROW_DATA;
    memset((void *)(uintptr_t)pane, 0, 0x30);
    c->x[8] = pane;
    rt_call(c, F_PANE_FIND, 2, w + LIST_LAYOUT, name_put(AT_NAME, "mc_List08"));
    uint64_t node = LD64(pane) ? rt_call(c, F_PANE_CHILD, 2, pane, S_ROW_CHILD) : 0;
    int made = 0;
    if (node) {
        rt_call(c, F_HANDLE_MAKE, 4, child, node, 0ull, 0ull);
        c->x[8] = part;
        rt_call(c, F_PANE_FIND, 2, child, S_ROW_PART);
        if (LD64(part)) {
            memset((void *)(uintptr_t)data, 0, ROW_DATA_BYTES);
            rt_call(c, F_ROW_INIT, 2, data, part);
            ST64(data + ROW_DATA_SELF, data);
            made = 1;
        }
        rt_call(c, F_HANDLE_DROP, 1, part);
        rt_call(c, F_HANDLE_DROP, 1, child);
    }
    rt_call(c, F_HANDLE_DROP, 1, pane);
    return made;
}

static void row8_free(Cpu *c) {
    uint64_t data = scratch + AT_ROW_DATA;
    if (row8_widget && LD64(data + ROW_DATA_SELF)) rt_call(c, LD64(LD64(data)), 1, data);   // its destructor, as the widget's own calls it
    ST64(data + ROW_DATA_SELF, 0);
    row8_widget = 0;
}

void creator_modify_laid(Cpu *c, uint64_t ui) {
    if (!list.eight) return;
    uint64_t w = LD64(ui + CREATOR_UI_CATS);
    Regs r;
    regs_keep(c, &r);
    if (row8_widget && row8_widget != w) row8_free(c);
    if (!row8_widget && scratch_made() && row8_make(c, w)) row8_widget = w;
    if (row8_widget) {
        rt_call(c, F_PANE_LABEL, 2, w + LIST_LAYOUT, name_put(AT_LABEL, list.offset ? "lay07" : "lay06"));
        // The drawer takes row 7's item and row data from the widget: it gets ours for this one call.
        uint64_t items = LD64(w + CREATOR_LIST_ITEMS), slot = LD64(w + LIST_ROW8);
        memcpy((void *)(uintptr_t)(scratch + AT_ITEMS), (void *)(uintptr_t)items, ROWS * ITEM);
        memcpy((void *)(uintptr_t)(scratch + AT_ITEMS + ROWS * ITEM), list.left_out, ITEM);
        ST64(w + CREATOR_LIST_ITEMS, scratch + AT_ITEMS);
        ST64(w + LIST_ROW8, scratch + AT_ROW_DATA);
        rt_call(c, F_ROW_DRAW, 3, w, (uint64_t)ROWS, 0xffull);
        ST64(w + LIST_ROW8, slot);
        ST64(w + CREATOR_LIST_ITEMS, items);
    } else {
        rt_log("creator modify: no Modify row beside facial hair: the list's layout has no 8th row");
        list.no_pane = 1, list.offset = 0;
        rt_call(c, F_LIST_BUILD, 1, ui);   // the game's 7 rows again, without ours
    }
    regs_back(c, &r);
}

void creator_modify_list_gone(Cpu *c) {
    if (!row8_widget || c->x[0] != row8_widget) return;
    Regs r;
    regs_keep(c, &r);
    row8_free(c);
    regs_back(c, &r);
}

void creator_modify_label(Cpu *c, uint64_t item, uint64_t pane) {
    static const UiTextId text[] = {UI_CREATOR_MODIFY, UI_CREATOR_SIZE, UI_CREATOR_SIDE, UI_CREATOR_UP, UI_CREATOR_FORWARD, UI_CREATOR_TILT, UI_CREATOR_RESET};
    uint32_t kind = LD16(item + CREATOR_ITEM_KIND);
    int blank = kind == CREATOR_KIND_BLANK;
    if ((kind < CREATOR_KIND_MODIFY || kind > CREATOR_KIND_RESET) && !blank) return;
    if (!scratch_made()) return;
    Regs r;
    regs_keep(c, &r);
    strncpy((char *)(uintptr_t)(scratch + AT_TEXT), blank ? "" : ui_text(text[kind - CREATOR_KIND_MODIFY]), TEXT_BYTES - 1);   // the last byte stays 0
    rt_call(c, F_PANE_TEXT, 3, pane, S_TEXT_PANE, scratch + AT_TEXT);
    regs_back(c, &r);
}

// ---- the window

static void slider_show(Cpu *c, uint64_t ui, int on) {
    uint64_t p = LD64(ui + UI_SLIDER);
    slider_up = on;
    if (!p || !LD64(p + PANEL_MADE) || (LD8(p + PANEL_UP) != 0) == on) return;
    uint64_t call = LD64(p + PANEL_CALL);
    ST8(p + PANEL_UP, on);
    ST64(p + PANEL_TIME, 0);
    if (call) rt_call(c, LD64(LD64(call)), 1, call);   // the last animation's call is destroyed
    ST64(p + PANEL_CALL_BODY, on ? OPENED_CALL : CLOSED_CALL);
    ST64(p + PANEL_CALL, p + PANEL_CALL_BODY);
    if (!on) rt_call(c, F_ANIM_RESET, 2, p, 0ull);
    uint64_t done = rt_call(c, LD64(LD64(p) + (on ? 0x10 : 0x18)), 1, p) & 1;
    ST8(p + PANEL_DONE, done);
    if (!done) rt_call(c, on ? F_ANIM_OPEN : F_ANIM_CLOSE, 1, p);
}

static void slider_set(Cpu *c, uint64_t ui, int number) {
    uint64_t p = LD64(ui + UI_SLIDER);
    if (!p) return;
    float bar = (float)number / 100.0f;
    c->v[0] = 0;
    memcpy(&c->v[0], &bar, sizeof bar);
    rt_call(c, F_BAR, 1, p);
    rt_call(c, F_NUMBER, 2, p, (uint64_t)number);
}

static int value_row(uint32_t row) { return (int)row - 1; }   // row 1 to 5: a value; 6: Reset

static void slider_follow(Cpu *c, uint64_t ui) {
    CreatorFit v;
    creator_fit_get(window.face, window.item, &v);
    slider_set(c, ui, number_of(&v, value_row(window.row)));
}

static void first_row_lock(uint64_t w, int locked) { ST8(w + LIST_BUTTONS + BUTTON_ENABLED, !locked); }

static void window_open(Cpu *c, uint64_t ui) {
    uint64_t w = LD64(ui + CREATOR_UI_CATS), b = LD64(w + CREATOR_LIST_ITEMS);
    uint32_t face, item;
    if (!avatar_hair_worn(&face, &item)) {
        sound(c, ui, UI_SOUND_NO);
        return;
    }
    uint8_t items[ROWS][ITEM] = {{0}};
    for (int i = 0; i < ROWS; i++) {
        item_put(items[i], (uint16_t)(i ? CREATOR_KIND_VALUE + i - 1 : CREATOR_KIND_BLANK));
        items[i][8] = 1, items[i][ITEM_SWATCH] = 1;
    }
    memcpy((void *)(uintptr_t)b, items, sizeof items);
    ST64(w + CREATOR_LIST_ITEMS + 8, b + sizeof items);
    window.open = 1, window.face = face, window.item = item, window.row = 1;
    window.back = LD32(ui + CREATOR_UI_CATEGORY);
    ST32(ui + CREATOR_UI_CATEGORY, 1);
    rt_call(c, F_LIST_LAY, 2, w, 1ull);
    first_row_lock(w, 1);
    rt_call(c, F_GRID_BUILD, 2, ui, (uint64_t)CREATOR_KIND_VALUE);
    slider_follow(c, ui);
    slider_show(c, ui, 1);
    sound(c, ui, UI_SOUND_OK);
    rt_log("creator modify: the window is open for hairstyle %u on face %u", item, face);
}

// The tab's own list again, its cursor on row.
static void list_again(Cpu *c, uint64_t ui, uint32_t row) {
    ST32(ui + CREATOR_UI_CATEGORY, row);
    rt_call(c, F_LIST_BUILD, 1, ui);
    rt_call(c, F_GRID_BUILD, 2, ui, (uint64_t)creator_ui_kind(ui));
}

static void window_close(Cpu *c, uint64_t ui) {
    CreatorFit v;
    creator_fit_get(window.face, window.item, &v);
    window.open = 0;
    slider_show(c, ui, 0);
    first_row_lock(LD64(ui + CREATOR_UI_CATS), 0);
    list_again(c, ui, window.back);
    rt_log("creator modify: the window is closed: size %d, side %d, up %d, forward %d, tilt %d", v.size, v.x, v.y, v.z, v.tilt);
}

static void window_step(Cpu *c, uint64_t ui, int by) {
    int which = value_row(window.row);
    if (which < 0 || which >= VALUES) return;
    CreatorFit was, v;
    creator_fit_get(window.face, window.item, &was);
    int number = number_of(&was, which) + by;
    if (number < 0 || number > 2 * MIDDLE) return;
    v = was;
    number_set(&v, which, number);
    if (!value_put(window.face, window.item, &was, v)) {
        sound(c, ui, UI_SOUND_NO);
        return;
    }
    slider_set(c, ui, number);
    sound(c, ui, UI_SOUND_SLIDER);
    if (TEST_HOOKS_ON()) rt_log("creator modify: row %d shows %d", which + 1, number);
}

static void window_ok(Cpu *c, uint64_t ui) {
    if (value_row(window.row) != VALUES) return;   // A does something on Reset alone
    CreatorFit was;
    creator_fit_get(window.face, window.item, &was);
    int put = value_put(window.face, window.item, &was, (CreatorFit){100, 0, 0, 0, 0});
    sound(c, ui, put ? UI_SOUND_OK : UI_SOUND_NO);
    if (put) rt_log("creator modify: hairstyle %u on face %u is unchanged again", window.item, window.face);
}

// One event: 1 when it is ours and the game must not see it.
static int event_taken(Cpu *c, uint64_t ui, uint32_t e) {
    uint64_t w = LD64(ui + CREATOR_UI_CATS);
    if (window.open) {
        window.row = LD32(ui + CREATOR_UI_CATEGORY);   // an Up or Down the game took since the last look
        if (e == EV_A) window_ok(c, ui);
        else if (e == EV_B) window_close(c, ui), sound(c, ui, UI_SOUND_BACK);
        else if (EV_LEFT(e)) window_step(c, ui, -1);
        else if (EV_RIGHT(e)) window_step(c, ui, 1);
        else {
            // The buttons that leave the tab or open another screen find the tab's own list.
            if (e == EV_X || e == EV_L || e == EV_R || e == EV_VIEW) window_close(c, ui);
            else if (EV_UP(e) || EV_DOWN(e)) first_row_lock(w, 1);
            return 0;
        }
        return 1;
    }
    if (e == EV_A && creator_ui_kind(ui) == CREATOR_KIND_MODIFY) {
        window_open(c, ui);
        return 1;
    }
    // The game's list goes round with Up and Down, and Left and Right take its first and its last row, but it knows only the
    // 7 rows it holds. In a list of 8, a move that has to end on the row left out shows the other 7, the cursor on that row.
    uint32_t row = LD32(ui + CREATOR_UI_CATEGORY);
    int over = (EV_UP(e) && row == 0) || (EV_DOWN(e) && row == ROWS - 1);
    if (list.eight && (over || (list.offset ? EV_LEFT(e) : EV_RIGHT(e)))) {
        list.offset = !list.offset;
        list_again(c, ui, list.offset ? ROWS - 1 : 0);
        sound(c, ui, UI_SOUND_CURSOR);
        return 1;
    }
    return 0;
}

void creator_modify_events(Cpu *c) {
    uint64_t ui = c->x[0], b = LD64(ui + UI_EVENTS), e = LD64(ui + UI_EVENTS + 8);
    if (b == e || !list.modify || LD16(ui + CREATOR_UI_TAB) != CREATOR_TAB_HAIR || (LD32(ui + CREATOR_UI_FOCUS) & 0xff) || !LD64(ui + CREATOR_UI_CATS)) return;
    Regs r;
    regs_keep(c, &r);
    // The game's own handling of an event comes after this loop, so only the first press of a frame is looked at with the
    // cursor where the player saw it; a second one in the same frame is rare and goes by the same cursor.
    uint64_t to = b;
    for (uint64_t at = b; at < e; at += 4) {
        uint32_t ev = LD32(at);
        if (event_taken(c, ui, ev)) continue;
        ST32(to, ev);
        to += 4;
    }
    ST64(ui + UI_EVENTS + 8, to);
    regs_back(c, &r);
}

void creator_modify_tick(Cpu *c) {
    if (!window.open && !slider_up) return;
    uint64_t ui = c->x[0];
    Regs r;
    regs_keep(c, &r);
    if (!window.open || LD16(ui + CREATOR_UI_TAB) != CREATOR_TAB_HAIR) {   // the game built another list over ours
        window.open = 0;
        slider_show(c, ui, 0);
    } else {
        uint32_t row = LD32(ui + CREATOR_UI_CATEGORY);
        if (row == 0) {   // the first row is no place for the cursor
            uint64_t w = LD64(ui + CREATOR_UI_CATS);
            row = 1;
            ST32(ui + CREATOR_UI_CATEGORY, row);
            rt_call(c, F_LIST_CURSOR, 3, w, 1ull, 0ull);
            rt_call(c, F_LIST_REDRAW, 1, w);
        }
        if (row != window.row) {
            window.row = row;
            slider_follow(c, ui);
        }
    }
    regs_back(c, &r);
}
