// runtime/ui/screen_page.cpp with the real Dear ImGui and no window: what of a mod's page reaches the draw list (tests/screen_page_test.py).
#include "../runtime/ui/screen_page.h"
#include "../runtime/ui/mod_box.h"
#include "../runtime/ui/button_tiles.h"
#include "../runtime/ui/game_font.h"
#include "../runtime/game_facts.h"
#include "../runtime/game_party.h"
#include "../runtime/game_tables.h"
#include "../runtime/ui/spoils_panel.h"
#include <stdlib.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vector>
#include <string>
static int fails, left;
#define WANT(ok, ...) do { if (!(ok)) fails++, printf("line %d: ", __LINE__), printf(__VA_ARGS__), puts(""); } while (0)
static void left_out(const char *) { left++; }
static const char *name(const char *n, void *) { return !strcmp(n, "label") ? "ab" : !strcmp(n, "with") ? "%s and %s" : NULL; }
// The player's tiles and the game's sheet, each there or not; what was drawn of them
static bool g_tiles, g_sheet;
static std::vector<int> g_tile, g_cell;
static ImVec4 g_at;
int button_tile_draw(ImDrawList *, int sym, float, float, float, ImU32) { return g_tiles ? g_tile.push_back(sym), 1 : 0; }
bool spoils_panel_icons(void) { return g_sheet; }
float button_tile_width(int, float h) { return h; }

// The game's sheets, tables and save, for ui/game_pics.cpp
struct Drawn { int sheet, id; ImVec2 a, b; ImU32 col; float top, bottom; };
static std::vector<Drawn> drawn;
static const int cells[GAME_SHEETS] = {48, 130, 156, 3, 32, 144, 18};
static unsigned wanted;   // sheets asked for, a bit each
static bool loaded, looks = true, hair = true, hair_never;
void game_icons_want(int sheet) { wanted |= 1u << sheet; }
int game_icons_count(int sheet) { return loaded ? cells[sheet] : 0; }
int game_icon_draw(ImDrawList *, int sheet, int id, ImVec2 a, ImVec2 b, ImU32 col, float top, float bottom) {
    if (sheet == GAME_SHEET_BUTTONS) return g_sheet ? g_cell.push_back(id), g_at = ImVec4(a.x, a.y, b.x, b.y), 1 : 0;
    WANT(id >= 0 && id < cells[sheet] && a.x < b.x && a.y < b.y && top >= 0 && bottom > top && bottom <= 1.0001f, "sheet %d, cell %d: %g to %g", sheet, id, top, bottom);
    return drawn.push_back({sheet, id, a, b, col, top, bottom}), 1;
}
int game_hair_up(int) { return hair ? 1 : hair_never ? -1 : 0; }
int game_hair_draw(ImDrawList *, int id, ImVec2 a, ImVec2 b, ImU32 col, float top, float bottom) { return hair ? drawn.push_back({-1, id, a, b, col, top, bottom}), 1 : 0; }
int game_fact_row(const char *n, const char *kind) { const size_t k = strlen(kind); return !strncmp(n, kind, k) && n[k] == '.' ? atoi(n + k + 1) : -1; }
const GameArt *game_art(int art) {
    static GameArt a;
    a.cell = (int16_t)(art == 14 ? -1 : art), a.ring = 2, a.tp_cost = art == 30 ? 1000 : 0;
    return art < 156 ? &a : nullptr;
}
const GameClass *game_class(int cls) { static GameClass c; return c.cell = (int16_t)(cls == 9 ? -1 : 17), cls < 10 ? &c : nullptr; }
int game_avatar_looks(int *hairstyle, int *color) { return *hairstyle = 1, *color = 2, looks; }
int game_face(int, int, int *cell, uint8_t c[4]) { return *cell = 143, c[0] = 200, c[1] = 100, c[2] = 50, c[3] = 64, 1; }
static size_t pic(const char *n, std::vector<float> at = {100, 100, 64, 64}, float W = 1280, float H = 720);

struct Page {
    std::vector<WasmPageShape> s;
    std::string text;
    Page &add(uint32_t what, std::vector<float> v, const char *t = "", uint32_t style = 0) {
        WasmPageShape p = {};
        p.what = what, p.style = style, p.color = p.line = 0xffffffff, p.at = (uint32_t)text.size(), p.len = (uint32_t)strlen(t);
        for (size_t i = 0; i < v.size(); i++) p.v[i] = v[i];
        text += t, s.push_back(p);
        return *this;
    }
};
static ImVec4 box, clip;   // round the corners added after the backdrop, and the last clip
static int g_empty[2];
static int draw(const Page &pg, float W = 1280, float H = 720) {   // corners the page's shapes added
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    const int before = dl->VtxBuffer.Size, wide = W / H > 1.7f;
    const WasmPage p = {pg.s.data(), pg.text.c_str(), (int)pg.s.size(), 0};
    screen_page_begin(ImGui::GetFont(), W, H, name);
    screen_page_draw(dl, ImGui::GetFont(), &p, W, H, 1, 1000, name, left_out);
    const int n = dl->VtxBuffer.Size - before, from = before + g_empty[wide];
    box = ImVec4(1e9f, 1e9f, -1e9f, -1e9f);
    for (int i = from; i < dl->VtxBuffer.Size; i++) {
        const ImVec2 q = dl->VtxBuffer[i].pos;
        box = ImVec4(fminf(box.x, q.x), fminf(box.y, q.y), fmaxf(box.z, q.x), fmaxf(box.w, q.y));
    }
    for (const ImDrawCmd &c : dl->CmdBuffer) if (c.ElemCount) clip = c.ClipRect;
    return n - g_empty[wide];
}
static size_t pic(const char *n, std::vector<float> at, float W, float H) { return drawn.clear(), draw(Page().add(WASM_PAGE_PICTURE, at, n), W, H), drawn.size(); }
static float measure(int what, const char *s, float size, float w = 0, float line = 0) { return screen_page_measure(nullptr, what, s, (uint32_t)strlen(s), size, w, line); }

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(2560, 1440), io.IniFilename = nullptr;
    unsigned char *px;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    ImGui::NewFrame();
    WANT(measure(WASM_MEASURE_WIDTH, "a", 20) == 0, "measured before there is a font");
    g_empty[1] = draw({}), g_empty[0] = draw({}, 1280, 800);
    WANT(g_empty[0] > 0 && draw({}) == 0, "the backdrop");
    // 16:9 in the middle, at any size
    draw(Page().add(WASM_PAGE_RECT, {100, 50, 200, 100, 0}), 2560, 1440);
    WANT(box.x == 200 && box.y == 100 && box.z == 600 && box.w == 300, "at 1440p: %g %g %g %g", box.x, box.y, box.z, box.w);
    draw(Page().add(WASM_PAGE_RECT, {100, 50, 200, 100, 0}), 1280, 800);
    WANT(box.x == 100 && box.y == 90 && box.z == 300 && box.w == 190, "at 1280x800: %g %g %g %g", box.x, box.y, box.z, box.w);
    // cut to the page, and to the mod's own part of it
    draw(Page().add(WASM_PAGE_RECT, {-100, -100, 3000, 3000, 0}), 1280, 800);
    WANT(clip.x == 0 && clip.y == 40 && clip.z == 1280 && clip.w == 760, "the page's cut: %g %g %g %g", clip.x, clip.y, clip.z, clip.w);
    draw(Page().add(WASM_PAGE_CLIP, {10, 20, 30, 40}).add(WASM_PAGE_RECT, {0, 0, 500, 500, 0}));
    WANT(clip.x == 10 && clip.y == 20 && clip.z == 40 && clip.w == 60, "its own cut: %g %g %g %g", clip.x, clip.y, clip.z, clip.w);
    draw(Page().add(WASM_PAGE_CLIP, {10, 20, 30, 40}).add(WASM_PAGE_CLIP, {0, 0, 0, 0}).add(WASM_PAGE_RECT, {0, 0, 500, 500, 0}));
    WANT(clip.z == 1280 && clip.w == 720, "the cut is over: %g %g", clip.z, clip.w);
    // texts: 8 corners a letter, with its shadow
    WANT(draw(Page().add(WASM_SHAPE_TEXT, {100, 100, 20, 0}, "{label}")) == 16 && draw(Page().add(WASM_SHAPE_TEXT, {100, 100, 20, 0}, "abcd")) == 32, "a text");
    const float ab = measure(WASM_MEASURE_WIDTH, "{label}", 20), aandb = measure(WASM_MEASURE_WIDTH, "{with|{label}|b}", 20);
    WANT(ab > 10 && ab < 40 && aandb > ab * 2 && measure(WASM_MEASURE_WIDTH, "ab", 20) == ab, "widths %g %g", ab, aandb);
    draw(Page().add(WASM_SHAPE_TEXT, {500, 100, 20, 0}, "abab", WASM_TEXT_RIGHT));
    WANT(box.z <= 502 && box.x > 420, "from the right: %g to %g", box.x, box.z);
    // cut with dots where it does not fit, as it is where it does; never in the middle of a character
    for (float room = 0; room < 260; room += 3) {
        const int n = draw(Page().add(WASM_PAGE_FIT, {100, 100, 20, room}, "a\xc3\xa9\xc3\xa9\xc3\xa9 bcd \xc3\xa9\xc3\xa9\xc3\xa9 long"));
        WANT(n >= 24 && (n < 130) && (box.z <= 100 + fmaxf(room, 40) + 2), "%g wide: %d corners to %g", room, n, box.z);
    }
    const float all = measure(WASM_MEASURE_WIDTH, "abcdef", 20);
    WANT(draw(Page().add(WASM_PAGE_FIT, {100, 100, 20, all + 0.01f}, "abcdef")) == 48, "a text that fits was cut");
    // lines
    const float three = measure(WASM_MEASURE_PARA, "abc abc abc", 20, measure(WASM_MEASURE_WIDTH, "abc ab", 20), 25);
    WANT(three == 75 && measure(WASM_MEASURE_PARA, "", 20, 50, 25) == 0 && measure(WASM_MEASURE_PARA, "a\nb", 20, 500, 25) == 50, "%g high", three);
    WANT(measure(WASM_MEASURE_PARA, "abcdef", 20, 0, 25) == 150, "no room at all is a letter a line");
    draw(Page().add(WASM_PAGE_PARA, {100, 100, 20, measure(WASM_MEASURE_WIDTH, "abc ab", 20), 25}, "abc abc abc"));
    WANT(box.w > 150 && box.w < 180 && box.x >= 99, "to %g", box.w);
    // wild measures
    for (float bad : {NAN, INFINITY, -INFINITY, -1.0f, 1e30f}) WANT(measure(WASM_MEASURE_WIDTH, "a", bad) == 0 && measure(WASM_MEASURE_PARA, "a", 20, bad, 20) == 0 && measure(WASM_MEASURE_PARA, "a", 20, 20, bad) == 0, "%g", bad);
    WANT(measure(WASM_MEASURE_WIDTH, "\xff", 20) == 0 && !left, "no text");
    // every piece draws, inside its place but for the cursor's tabs
    for (uint32_t k = 0; k < WASM_PIECES; k++) {
        const int n = draw(Page().add(WASM_PAGE_PIECE, {200, 200, 100, 40}, k == WASM_PIECE_BUTTON ? "{button.x}" : "", k));
        WANT(n > 0 && box.x >= 190 && box.y >= 180 && box.z <= 310 && box.w <= 250, "piece %u: %d corners, %g %g %g %g", k, n, box.x, box.y, box.z, box.w);
    }
    WANT(draw(Page().add(WASM_PAGE_PIECE, {200, 200, 100, 40}, "x", WASM_PIECE_BUTTON)) == 0, "a letter is no button");
    // the bar, from the right; Minus alone on the left
    draw(Page().add(WASM_PAGE_HINT, {}, "Back", WASM_BUTTON_B));
    WANT(box.z > 1200 && box.z < 1262 && box.x > 1100 && box.y > 680, "hint: %g to %g", box.x, box.z);
    const float first = box.x;
    draw(Page().add(WASM_PAGE_HINT, {}, "Back", WASM_BUTTON_B).add(WASM_PAGE_HINT, {}, "Turn", WASM_BUTTON_SIDES));
    WANT(box.x < first - 20, "the second hint: %g", box.x);
    draw(Page().add(WASM_PAGE_HINT, {}, "More", WASM_BUTTON_MINUS));
    WANT(box.x >= 20 && box.z < 160, "Minus: %g to %g", box.x, box.z);
    WANT(draw(Page().add(WASM_PAGE_NOTE, {}, "Nobody is here")) > 90 && box.x == 0 && box.z == 1280, "the note");
    // the game's pictures: a sheet is asked for once a picture of it is, and no other
    WANT(!wanted, "a sheet nobody named: %x", wanted);
    WANT(pic("class.1") == 0 && wanted == 1u << GAME_SHEET_CLASSES, "a class: %x", wanted);
    wanted = 0;
    WANT(pic("art.13") == 0 && wanted == (1u << GAME_SHEET_ARTS | 1u << GAME_SHEET_ART_RINGS), "an art: %x", wanted);
    wanted = 0;
    WANT(pic("pc.3") == 0 && wanted == 1u << GAME_SHEET_FACES, "a character: %x", wanted);
    wanted = 0;
    WANT(pic("pc.0") == 0 && wanted == 1u << GAME_SHEET_AVATAR, "the player: %x", wanted);
    wanted = 0, loaded = true;
    WANT(pic("art.13") == 2 && drawn[0].sheet == GAME_SHEET_ART_RINGS && drawn[0].id == 2 && drawn[1].sheet == GAME_SHEET_ARTS && drawn[1].id == 13, "an art: its ring, then itself");
    WANT(fabsf(drawn[0].a.x + drawn[0].b.x - 264) < 0.01f && fabsf((drawn[0].b.x - drawn[0].a.x) * 96 / 160 - 64) < 0.01f, "the ring fills its place");
    WANT(draw(Page().add(WASM_PAGE_PICTURE, {100, 100, 64, 64}, "art.30")) == 16 && draw(Page().add(WASM_PAGE_PICTURE, {100, 100, 64, 64}, "art.13")) == 0, "the mark for TP");
    WANT(pic("art.200") == 0 && pic("art.14") == 0 && pic("nothing") == 0 && pic("") == 0 && pic("class.9") == 0 && pic("class.10") == 0 && pic("pc.23") == 0 && pic("art.13", {100, 100, 0, 64}) == 0, "none there");
    WANT(pic("class.1", {100, 100, 200, 40}, 2560, 1440) == 1 && drawn[0].a.x == 360 && drawn[0].b.x == 440 && drawn[0].a.y == 200 && drawn[0].b.y == 280, "in the middle: %g to %g", drawn[0].a.x, drawn[0].b.x);
    for (int row = 0; row < GAME_PCS; row++)
        for (auto at : {std::vector<float>{100, 100, 50, 48}, {100, 100, 50, 50}, {100, 100, 50, 200}, {100, 100, 200, 20}}) {
            const std::string n = "pc." + std::to_string(row);
            WANT(pic(n.c_str(), at) == (row ? 1 : 2) && drawn[0].id == (row ? row - 1 : 143), "%s", n.c_str());
            for (const Drawn &d : drawn) WANT(fabsf(d.bottom - d.top - (d.b.y - d.a.y) / (d.b.x - d.a.x)) < 0.001f, "%s: %g to %g", n.c_str(), d.top, d.bottom);   // no face is stretched
        }
    pic("pc.0");
    WANT(drawn[0].col == 0xffffffff && drawn[1].sheet == -1 && drawn[1].id == 143 && drawn[1].col == IM_COL32(100, 50, 25, 255), "the hair's color: %08x", drawn[1].col);
    WANT(drawn[0].a.x == drawn[1].a.x && drawn[0].b.y == drawn[1].b.y && drawn[0].top == drawn[1].top && drawn[0].bottom == drawn[1].bottom, "the hair lies on the head");
    hair = false;
    WANT(pic("pc.0") == 0, "no gray head while its hair is made");
    hair_never = true;
    WANT(pic("pc.0") == 1, "the head alone when its hair can't be made");
    hair_never = false;
    looks = false;
    WANT(pic("pc.0") == 0 && !wanted, "no save");
    // a button is the player's tile, else the game's own icon, else a plain disc
    static const struct { const char *name; int sym; uint32_t hint; } kButtons[] = {
        {"a", SYM_A, WASM_BUTTON_A}, {"b", SYM_B, WASM_BUTTON_B}, {"x", SYM_X, WASM_BUTTON_X}, {"y", SYM_Y, WASM_BUTTON_Y},
        {"l", SYM_L, WASM_BUTTON_L}, {"r", SYM_R, WASM_BUTTON_R}, {"plus", SYM_PLS, WASM_BUTTON_PLUS}, {"minus", SYM_MNS, WASM_BUTTON_MINUS}};
    for (const auto &b : kButtons) {
        const std::string t = std::string("{button.") + b.name + "}";
        const Page piece = Page().add(WASM_PAGE_PIECE, {200, 200, 100, 40}, t.c_str(), WASM_PIECE_BUTTON), bar = Page().add(WASM_PAGE_HINT, {}, "", b.hint);
        for (const Page *pg : {&piece, &bar}) {
            g_tile.clear(), g_cell.clear(), g_tiles = g_sheet = true;
            WANT(draw(*pg) == 0 && g_tile == std::vector<int>{b.sym} && g_cell.empty(), "%s: not its tile alone", b.name);
            g_tile.clear(), g_tiles = false;
            WANT(draw(*pg) == 0 && g_cell == std::vector<int>{b.sym}, "%s: not the game's icon alone", b.name);
            g_cell.clear(), g_sheet = false;
            WANT(draw(*pg) > 0 && g_cell.empty() && g_tile.empty(), "%s: no disc", b.name);
        }
    }
    g_sheet = true;
    draw(Page().add(WASM_PAGE_PIECE, {200, 200, 100, 32}, "{button.a}", WASM_PIECE_BUTTON));
    WANT(fabsf(g_at.x - 227) < 0.1f && fabsf(g_at.z - 273) < 0.1f && fabsf(g_at.y - 191) < 0.1f && fabsf(g_at.w - 241) < 0.1f, "the icon at %g %g %g %g", g_at.x, g_at.y, g_at.z, g_at.w);
    g_cell.clear();
    draw(Page().add(WASM_SHAPE_TEXT, {100, 100, 20, 0}, "{button.a} or {button.b}, not {button.x}"));
    WANT((g_cell == std::vector<int>{SYM_A, SYM_B, SYM_X}), "%d icons in a line of text", (int)g_cell.size());
    g_sheet = false;
    WANT(!left, "%d good shapes were left out", left);
    // a bad shape goes alone
    WANT(draw(Page().add(WASM_PAGE_RECT, {NAN, 0, 10, 10}).add(WASM_PAGE_RECT, {5, 5, 10, 10}).add(999, {})) > 0 && left == 2, "two bad ones of three: %d", left);
    printf("%s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
