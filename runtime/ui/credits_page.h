// The F1 menu's Credits tab (ui/credits_page.cpp): the people on the left, what the selected one did on the right.
#pragma once

// Draws the page into the rest of the window, bottom pixels short of its end (the menu's bottom row). Present path only.
void credits_page(float scale, float bottom);
// The row of the list that shows name, or whose GitHub name it is (the collaborators, then the contributors), -1: nobody's.
int credits_page_row(const char *name);
// The tab, which opens in the next frames, has its cursor on this row instead of the first one.
void credits_page_open(int row);
// The right side is longer than its pane, as of the last frame drawn: the footer of Menu style Game shows how to scroll it.
bool credits_page_scrolls(void);
