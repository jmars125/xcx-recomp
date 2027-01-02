// The game's pictures by name (game_pics.h).
#include "game_pics.h"
#include "game_font.h"
#include "../game_facts.h"
#include "../game_party.h"
#include "../game_tables.h"
#include <float.h>
#include <algorithm>

static bool there(int sheet) {
    if (game_icons_count(sheet)) return true;
    game_icons_want(sheet);
    return false;
}

static bool art(ImDrawList *dl, ImFont *font, int row, ImVec2 c, float size, ImU32 tint) {
    const GameArt *a = game_art(row);
    if (!a || a->cell < 0) return false;
    const bool ring = there(GAME_SHEET_ART_RINGS), inner = there(GAME_SHEET_ARTS);   // both asked for in the same frame
    if (!ring || !inner) return false;
    // the place holds the ring. In the sheets its disc is 96 of a cell's 160 texels and the art's 72 of 88; in game the ring's disc is 1.27
    // times the art's
    const float r = size * 0.5f / 1.27f, rim = size * 0.5f * 160 / 96, in = r * 88 / 72;
    game_icon_draw(dl, GAME_SHEET_ART_RINGS, a->ring, ImVec2(c.x - rim, c.y - rim), ImVec2(c.x + rim, c.y + rim), tint);
    game_icon_draw(dl, GAME_SHEET_ARTS, a->cell, ImVec2(c.x - in, c.y - in), ImVec2(c.x + in, c.y + in), tint);
    if (a->tp_cost > 0) {   // the game's mark for an art that costs TP: low on the disc, never as dark as a dimmed icon
        const float fs = r * 0.95f, w = font->CalcTextSizeA(fs, FLT_MAX, 0, "TP").x;
        const ImVec4 t = ImGui::ColorConvertU32ToFloat4(tint);
        const auto lit = [](float v) { return (int)(255 * (0.37f + 0.63f * v)); };
        const ImVec2 at(c.x - w * 0.5f, c.y + r * 0.02f);
        const float off = std::max(1.0f, fs * 0.08f);
        dl->AddText(font, fs, ImVec2(at.x + off, at.y + off), IM_COL32(0, 0, 0, (int)(160 * t.w)), "TP");
        dl->AddText(font, fs, at, IM_COL32(lit(t.x), lit(t.y), lit(t.z), (int)(255 * t.w)), "TP");
    }
    return true;
}

static ImU32 times(ImU32 tint, const uint8_t rgba[4]) {   // rgba: a color and its strength, 128 whole
    const ImVec4 t = ImGui::ColorConvertU32ToFloat4(tint);
    const float k = std::min(1.0f, rgba[3] / 128.0f);
    return IM_COL32((int)(rgba[0] * k * t.x), (int)(rgba[1] * k * t.y), (int)(rgba[2] * k * t.z), (int)(255 * t.w));
}

static bool face(ImDrawList *dl, int row, ImVec2 a, ImVec2 b, ImU32 tint) {
    // a cell is square and a head begins about a twentieth below its top; a wide place cuts the shoulders, a high one gets a square
    const float w = b.x - a.x;
    if (b.y - a.y > w) a.y = (a.y + b.y - w) * 0.5f, b.y = a.y + w;
    const float high = (b.y - a.y) / w, top = std::min(6 / 112.0f, 1 - high), end = top + high;
    if (row > 0) return row < GAME_PCS && there(GAME_SHEET_FACES) && game_icon_draw(dl, GAME_SHEET_FACES, row - 1, a, b, tint, top, end);
    int hair, color, at;
    uint8_t rgba[4];
    if (!game_avatar_looks(&hair, &color) || !game_face(hair, color, &at, rgba)) return false;
    // both asked for in one frame, and no head before its hair: it would show gray
    const bool sheet = there(GAME_SHEET_AVATAR);
    if (!game_hair_up(at) || !sheet) return false;
    if (!game_icon_draw(dl, GAME_SHEET_AVATAR, at, a, b, tint, top, end)) return false;
    game_hair_draw(dl, at, a, b, times(tint, rgba), top, end);
    return true;
}

bool game_pic_draw(ImDrawList *dl, ImFont *font, const char *name, ImVec2 p0, ImVec2 p1, ImU32 tint) {
    const float size = std::min(p1.x - p0.x, p1.y - p0.y);
    const ImVec2 c((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    if (size <= 0) return false;
    int row = game_fact_row(name, "art");
    if (row >= 0) return art(dl, font, row, c, size, tint);
    if ((row = game_fact_row(name, "pc")) >= 0) return face(dl, row, p0, p1, tint);
    const GameClass *k = (row = game_fact_row(name, "class")) >= 0 ? game_class(row) : nullptr;
    if (!k || k->cell < 0 || !there(GAME_SHEET_CLASSES)) return false;
    return game_icon_draw(dl, GAME_SHEET_CLASSES, k->cell, ImVec2(c.x - size * 0.5f, c.y - size * 0.5f), ImVec2(c.x + size * 0.5f, c.y + size * 0.5f), tint) != 0;
}
