// The game's own numeral font and icon sheets for our overlays (the Battle spoils panel, Feats, the mod catalog's tutorials, the numerals in
// mods' boxes, the buttons and pictures of mods' pages), read from the player's game files when first needed (ui/font/numeric.wifnt,
// ui/image/font_icon.wilay, ui/image/icon_*.wilay); nothing of them ships with the port. The file
// formats are described at the top of game_font.cpp.
#pragma once
#include <stdint.h>
#include <vulkan/vulkan.h>
#include "imgui.h"

// ---- the numeral font, glyphs in the menu's own atlas (so drawing it costs what any ImGui text costs)
// Adds a font of px pixels to fa: Roboto's glyphs in ranges, over them the game font's as custom rects. NULL when the
// game file can't be read or parsed; then nothing is added and the caller keeps Roboto. Call before the atlas is built.
ImFont *game_font_add(ImFontAtlas *fa, float px, const void *roboto_ttf, int roboto_size, const ImWchar *ranges);
// After fa->Build(): draws the glyphs into the atlas's alpha pixels (from the game's distance field). Frees what
// game_font_add kept. Safe to call when game_font_add returned NULL.
void game_font_bake(ImFontAtlas *fa);
// For numbers drawn large (the Feats screen's records, 3 times the font's size): the digits, comma, period and minus are
// in the font a second time, drawn at GAME_FONT_LARGE times its size and measured as the plain ones are. Writes s to out
// with those characters in place of the plain ones where font has them; the rest, and any other font, stay as they are.
static const float GAME_FONT_LARGE = 3.2f;
const char *game_font_large(ImFont *font, const char *s, char *out, size_t n);
// How far in from the pen the ink of s's first character starts, as a share of the size (0 for other characters and fonts).
float game_font_lead(ImFont *font, const char *s);

// ---- the game's icon sheets (each a BC7 texture of cells), their own Vulkan images
enum {
    GAME_SHEET_BUTTONS,     // ui/image/font_icon.wilay (8 x 6 of 46 x 50 px)
    GAME_SHEET_ITEMS,       // ui/image/icon_item.wilay (10 x 13 of 36 x 36 px)
    GAME_SHEET_ARTS,        // icon_arts_inner: an art's picture (12 x 13 of 88), game_tables.h has its cell
    GAME_SHEET_ART_RINGS,   // icon_arts_base: the ring round it (3 of 160)
    GAME_SHEET_FACES,       // icon_face_pc_diagonal_atlas: the characters, row 1 first (16 x 2 of 112)
    GAME_SHEET_AVATAR,      // icon_face_avatar: the player's own, by hairstyle (16 x 9 of 112), the hair gray
    GAME_SHEET_CLASSES,     // icon_class: the emblems (9 x 2 of 104)
    GAME_SHEETS
};
enum { GAME_ICONS_POOL = GAME_SHEETS + 2 };   // the descriptor sets they can take
void game_icons_want(int sheet);      // the next game_icons_up loads it. Nothing is read of a sheet nobody wants
// Loads the wanted sheets that are not there yet and makes their images and ImGui textures; how many there are (the draw calls do nothing for
// others). Before a frame is recorded.
int game_icons_up(VkPhysicalDevice phys, VkDevice dev, VkQueue q, uint32_t queue_family);
void game_icons_down(VkDevice dev);   // after the queue is idle, before ImGui_ImplVulkan_Shutdown
int game_icons_count(int sheet);      // cells in the sheet, 0 when it isn't loaded
// Draws cell id of a sheet into [p0, p1] tinted by col, or only what of it lies between two heights (0 its top, 1 its end). 0 when there is no
// such cell.
int game_icon_draw(ImDrawList *dl, int sheet, int id, ImVec2 p0, ImVec2 p1, ImU32 col, float top = 0, float bottom = 1);
// The hair of cell id of GAME_SHEET_AVATAR alone. 1: there; 0: the next game_icons_up makes it; -1: it can't be made.
int game_hair_up(int id);
// Draws it for col to dye, over that cell in the same place. 0 when it is not there.
int game_hair_draw(ImDrawList *dl, int id, ImVec2 p0, ImVec2 p1, ImU32 col, float top, float bottom);
// Draws a controller glyph tile (an input_glyphs.h art id: Xbox, PlayStation, Steam or keyboard artwork) into [p0, p1]
// tinted by col; each tile becomes a small ImGui texture the first time it is drawn. 0 when the tile or the device is missing.
// In both draw calls dl NULL draws nothing and only answers.
enum { GAME_GLYPH_TILES = 96 };   // tiles kept, a descriptor set each: the menu's buttons in every style and appearance
int game_glyph_draw(ImDrawList *dl, int art, ImVec2 p0, ImVec2 p1, ImU32 col);
