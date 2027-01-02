// The game's own pictures for the pages of mods (docs/mod-screens.md), by name: "art.<row>" an art's round icon with the ring of its weapon,
// "pc.<row>" a character's portrait (the player's with their hair), "class.<row>" a class's emblem. From the player's copy of the game's sheets
// (game_font.h), each read once a page first asks for a picture of it; nothing of them is ours.
#pragma once
#include "imgui.h"

// In the middle of the place, as large as fits; the tint is multiplied in. false when the game has no such picture, and in the frame its sheet is
// first asked for (game_icons_up loads it before the next): nothing is drawn.
bool game_pic_draw(ImDrawList *dl, ImFont *font, const char *name, ImVec2 p0, ImVec2 p1, ImU32 tint);
