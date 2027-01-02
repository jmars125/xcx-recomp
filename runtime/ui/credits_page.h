// The F1 menu's Credits tab (ui/credits_page.cpp): the people on the left, what the selected one did on the right.
#pragma once

// Draws the page into the rest of the window, bottom pixels short of its end (the menu's bottom row). Present path only.
void credits_page(float scale, float bottom);
// The right side is longer than its pane, as of the last frame drawn: the footer of Menu style Game shows how to scroll it.
bool credits_page_scrolls(void);
