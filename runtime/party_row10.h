// A tenth row of the main menu's sub-list (runtime/party_row10.c). The numbers are recomp/party_row10.py's KINDS too.
#pragma once
#include <stdint.h>

enum {
    ROW10_BIND,       // the view's panes are bound (x0: the view's footer, the last part)
    ROW10_UNBIND,     // the view ends
    ROW10_STEP,       // once a frame
    ROW10_COUNT,      // the list's frame for a number of rows
    ROW10_ROW,        // a function that takes a row number in x2
    ROW10_SELECTED,   // a function on the selected row
    ROW10_DESELECT,
    ROW10_SELECT,
    ROW10_DOT,        // (menu, list, child): has it the red dot
    ROW10_SET_DOT,    // (view, list, row, dot)
};

// 1 when this view of the menu has its tenth sub-list row.
int party_row10_ready(uint64_t view);
