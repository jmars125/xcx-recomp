// In-game updates, the screens (runtime/update_check.c has the data): the version plate in the F1 menu's title strip,
// its footer hint, the update window over F1, and the title screen's card. All drawn on the present path; none of it
// touches the network (upd_status reads a snapshot).
//
// The way in is the version at the top right of the F1 title strip: while a newer release is out it becomes a small
// plate, "0.2.0 · 0.2.1 available" with a mint dot (amber and "important fix" for a release marked critical), and Y on a
// pad, U on the keyboard or a click opens the update window. Under RecompLauncher it reads the full version text, then
// "· RecompLauncher", and opens nothing (the launcher does the updating, and its rules forbid a check of ours).
// version: the F1 menu's full version text (menu.cpp menu_version, with the build hash and the game version), which the
// plate would otherwise hide: the window's "You have" row shows it.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "imgui.h"

// Once per overlay frame, before the menu decides whether it has anything to draw: notices the title screen (it starts
// the day's check, upd_title_screen) and runs the card's clock. A load and a compare while nothing changes.
void upd_ui_tick(bool menu_open);
// The card is on screen: the overlay has something to draw.
bool upd_ui_live(void);
// The card, drawn at the left of the 16:9 picture (X, Y its top left, H its height in pixels); pad: the last input
// was a pad (the prompt shows Minus and Plus, else F1).
void upd_ui_card(ImDrawList *dl, float X, float Y, float H, bool pad);

// The title strip's plate, in the Game look: right-aligned to right, centered on cy, text of size fs (today's version
// text's), scale the menu's; pad: the last input was a pad (the Y cap, else U). With nothing newer (or the check off) it
// draws the version text as the menu always had it, which a click turns into the status window.
void upd_ui_plate_game(const char *version, float right, float cy, float fs, float scale, bool pad);
// The same in the Classic look, on the title line, right-aligned in the window.
void upd_ui_plate_classic(const char *version, bool pad);
// "See 0.2.1" for the footer's hints (the Game look's hint line) while a newer release is out; false otherwise.
bool upd_ui_see(char *out, size_t n);
// Y (or U while no text field has the keyboard) opens the update window while a newer release is out, else the status
// window (how the check stands, with Check now). The menu calls it only while nothing else (a prompt, a popup, a list)
// has the input.
void upd_ui_keys(bool typing);

// The update window (or the status window) over F1, in the menu's style (look::on). Up from the plate or the card until
// B, Esc or a choice.
bool upd_ui_window_up(void);
void upd_ui_window(const char *version, uint32_t w, uint32_t h, float scale, bool pad);
bool upd_ui_launcher(void);       // RecompLauncher started the game: the Game tab's row is greyed (its rules)
