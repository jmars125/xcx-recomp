// A tenth row of the main menu's sub-list (XCX DE 2.0.0; recomp/party_row10.py checks the build), so the Party list has room
// for a mod's page (mod_screen.h) when a save has a Skell and the nine game rows are all shown.
//
// The menu's view holds nine sub-list rows of 0xb8 bytes at +0x680; the selected row's number follows right after them,
// so a tenth row can't go there. Everything else has room for ten (the menu's list of shown rows holds ten numbers). The
// tenth row lives in a small view of our own, as its row 0, and is bound to the pane mc_SubMenuTitle10 the layout copy has
// (party_layout.c) with the game's own code. The game's functions that take a row number get our view and row 0 when
// they are asked for sub row 9; those that work on the selected row get our view while the tenth row is selected. In both
// the game's code does the work, so the row looks, moves and grays as the others.
//
// When the layout has no tenth pane (a mod's copy of the file, another version) nothing is bound and the list stays as
// it was: the mod's row hides itself while the nine are shown (mod_menu_adapter.c).
#include "host.h"
#include "party_layout.h"
#include "party_row10.h"
#include "mod_screen.h"
#include <string.h>

#define MAIN 0x7000000000ull
#define F_FIND_PANE (MAIN + 0x560334)     // (parent handle, name), x8: the handle it fills; {0, -1} when there is none
#define F_ROW_CLEAR (MAIN + 0x66c69c)     // (row)
#define F_ROW_BIND (MAIN + 0x66a9e0)      // (row, pane handle, the view's ring of "new" dots)
#define F_ROW_STEP (MAIN + 0x66c880)      // (row + 0x58): its animation, once a frame
#define F_SHOW_ROW (MAIN + 0x560464)      // (row, shown)
#define F_DOT_LEAVE (MAIN + 0x6a1ed4)     // (row + 0x18): out of the ring
#define F_SELECT (MAIN + 0x66c16c)        // (view, row)
#define F_DESELECT (MAIN + 0x66c208)      // (view)

// The view
#define V_SUB_LIST 0x90                   // handle of mc_SubMenuTitle
#define V_ROWS 0x680
#define V_SELECTED 0xcf8                  // the sub-list's selected row, -1 none
#define V_DOTS 0xd00
#define V_LIST 0xd10                      // 0 the main rows, 1 the sub-list
#define V_FOOTER 0xd18
#define TENTH 9
#define MENU_VIEW 0x98                    // the view in the menu
#define MENU_SHOWN 0x1160                 // the children the sub-list shows, by row: ten numbers

#define ROW (V_ROWS)                      // our view's row 0
#define HANDLE V_FOOTER                   // after our view: a handle and the pane's name
#define NAME (HANDLE + 0x10)
#define SIZE (NAME + 0x20)

static uint64_t ours;                     // our view, process lifetime
static uint64_t bound;                    // the menu's view our row belongs to; 0 none. Only the game's UI thread uses these.

static void drop(Cpu *c, uint64_t handle) {   // a handle's count goes down; at 0 the object's own end runs
    uint64_t o = LD64(handle);
    ST64(handle, 0);
    if (!o) return;
    uint32_t n = LD32(o + 0x18) - 1;
    ST32(o + 0x18, n);
    if ((int32_t)n <= 0) rt_call(c, LD64(LD64(o) + 8), 1, o);
}

static void bind(Cpu *c, uint64_t view) {
    // The copy of the layout is the run's: with its mod turned off since, the row is bound all the same, or its pane would stand there empty.
    if (!party_layout_made() && !mod_screen_rows(MOD_LIST_PARTY)) return;
    if (bound) { rt_log("party row 10: another menu is open; its list keeps nine rows"); return; }
    if (!ours) {
        void *b = mem_kernel_alloc(SIZE, 16);
        if (!b) return;
        ours = (uint64_t)(uintptr_t)b;
    }
    memset((void *)(uintptr_t)ours, 0, SIZE);
    memcpy((void *)(uintptr_t)(ours + NAME), "mc_SubMenuTitle10", 18);
    ST32(ours + V_LIST, 1);
    ST32(ours + V_SELECTED, 0xffffffffu);
    if (!LD64(view + V_SUB_LIST)) return;
    c->x[8] = ours + HANDLE;
    rt_call(c, F_FIND_PANE, 2, view + V_SUB_LIST, ours + NAME);
    if (!LD64(ours + HANDLE) || LD32(ours + HANDLE + 8) == 0xffffffffu) {
        drop(c, ours + HANDLE);
        static int logged;
        if (!logged++) rt_log("party row 10: the main menu's layout has no tenth row");
        return;
    }
    rt_call(c, F_ROW_CLEAR, 1, ours + ROW);
    rt_call(c, F_ROW_BIND, 3, ours + ROW, ours + HANDLE, view + V_DOTS);
    drop(c, ours + HANDLE);
    rt_call(c, F_SHOW_ROW, 2, ours + ROW, 0ull);
    bound = view;
}

static void unbind(Cpu *c) {
    bound = 0;
    rt_call(c, F_DOT_LEAVE, 1, ours + ROW + 0x18);
    drop(c, ours + ROW);
}

int party_row10_ready(uint64_t view) { return view && view == bound; }

static int tenth_selected(uint64_t view) { return LD32(view + V_LIST) == 1 && LD32(view + V_SELECTED) == TENTH; }

// Entry hooks, before the game's function (see party_row10.h). 1: answered; 0: the function runs, on the view and row
// left in x0 and x2.
int rt_party_row10(Cpu *c, int what) {
    // The menu keeps the red dots of a main row's children in room for nine; a tenth child would use the next main row's. Only a list with a
    // row of ours has ten, and its last, Return to Skell, never has a dot.
    if (what == ROW10_DOT) return (uint32_t)c->x[1] == 1 && (uint32_t)c->x[2] == TENTH ? c->x[0] = 0, 1 : 0;
    if (what == ROW10_SET_DOT) {   // while the list is built the game stores the shown child after this call; its dot is then ROW10_DOT's 0 already
        if ((uint32_t)c->x[1] == 1 && (uint32_t)c->x[2] <= TENTH && LD32(c->x[0] - MENU_VIEW + MENU_SHOWN + 4 * (uint32_t)c->x[2]) == TENTH) c->x[3] = 0;
        return 0;
    }
    uint64_t view = what == ROW10_BIND ? c->x[0] - V_FOOTER : c->x[0], saved[19], lr = c->x[30];
    if (what != ROW10_BIND && (!bound || view != bound)) return 0;
    uint32_t a = (uint32_t)c->x[1], row = (uint32_t)c->x[2];
    int answered = 0;
    memcpy(saved, c->x, sizeof saved);
    switch (what) {
    case ROW10_BIND: bind(c, view); break;
    case ROW10_UNBIND: unbind(c); break;
    case ROW10_STEP: rt_call(c, F_ROW_STEP, 1, ours + ROW + 0x58); break;
    case ROW10_COUNT:                       // (view, list, rows shown): the game blanks the rows after the last, up to 9
        if (a == 1 && row <= TENTH) rt_call(c, F_SHOW_ROW, 2, ours + ROW, 0ull);
        break;
    case ROW10_ROW:                         // (view, list, row, ...)
        if (a == 1 && row == TENTH) saved[0] = ours, saved[2] = 0;
        break;
    case ROW10_SELECTED:                    // (view): the selected row's animation
        if (tenth_selected(view)) saved[0] = ours;
        break;
    case ROW10_DESELECT:
        if (!tenth_selected(view)) break;
        rt_call(c, F_DESELECT, 1, ours);
        ST32(view + V_SELECTED, 0xffffffffu);
        answered = 1;
        break;
    case ROW10_SELECT:                      // (view, row)
        if (LD32(view + V_LIST) != 1 || LD32(view + V_SELECTED) == a) break;
        if (tenth_selected(view)) {
            rt_call(c, F_DESELECT, 1, ours);
            ST32(view + V_SELECTED, 0xffffffffu);
        } else if (a == TENTH) {
            rt_call(c, F_DESELECT, 1, view);
            rt_call(c, F_SELECT, 2, ours, 0ull);
            ST32(view + V_SELECTED, TENTH);
            answered = 1;
        }
        break;
    }
    memcpy(c->x, saved, sizeof saved);
    c->x[30] = lr;
    return answered;
}
