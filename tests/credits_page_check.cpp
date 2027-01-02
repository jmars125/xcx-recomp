// runtime/ui/credits_page.cpp with the real Dear ImGui and no window (tests/credits_page_test.py): keys go in, the cursor and the
// two panes are looked at. The look kit, the option rows and the scrolling are stand-ins with the same layout.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"
#include "../runtime/ui/credits_page.h"
#include "../runtime/ui/menu_look.h"
#include "../runtime/ui/menu_nav.h"
#include "../runtime/ui/option_rows.h"
#include "../runtime/ui/update_ui.h"
extern "C" {
#include "credits.h"
#include "mod_library.h"
int g_test_hooks;
char rt_port_version[32] = "9.9.0";
const char *test_key(const char *) { return NULL; }
void rt_log(const char *, ...) {}
static int said_loading, said_unreachable;
const char *menu_text(UiTextId id) {
    said_loading += id == UI_MODS_LOADING, said_unreachable += id == UI_CREDITS_MODS_UNREACHABLE;
    return id == UI_CREDITS_MOD_AUTHORS ? "Mod authors" : id == UI_CREDITS_CHEATS ? "Cheat codes" : "text";
}
static int lib_state = 1, lib_count = 3;
void modlib_authors(ModLibAuthors *out) {
    out->state = lib_state, out->count = lib_count;
    strcpy(out->rows[0].author, "ann"), strcpy(out->rows[0].name, "One");
    strcpy(out->rows[1].author, "ben"), strcpy(out->rows[1].name, "Two");
    strcpy(out->rows[2].author, "ann"), strcpy(out->rows[2].name, "Three");
}
}
static bool game_look, first, covered;
static float width = 1400;
bool upd_ui_window_up(void) { return covered; }
namespace look {
bool on(void) { return game_look; }
void plate(ImDrawList *, ImVec2, ImVec2, float, ImU32) {}
void row_plate(ImDrawList *, ImVec2, ImVec2, float, float, bool, bool) {}
float draw_wrapped(ImDrawList *dl, ImVec2 o, float width, float size, ImU32 col, const char *t) {
    dl->AddText(ImGui::GetFont(), size, o, col, t, NULL, width);
    return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, width, t).y;
}
}
void opt_group(UiTextId) { ImGui::Dummy(ImVec2(10, 30)); }
bool opt_take_focus_first(void) { const bool was = first; first = false; return was; }
void notes_scroll(float h) {
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown)) ImGui::SetScrollY(ImGui::GetScrollY() + h * 0.8f);
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp)) ImGui::SetScrollY(ImGui::GetScrollY() - h * 0.8f);
}

static int fails;
#define WANT(ok, ...) do { if (!(ok)) fails++, printf("line %d (%s): ", __LINE__, game_look ? "game" : "classic"), printf(__VA_ARGS__), puts(""); } while (0)

static ImGuiID tabs_id, continue_id;
static ImGuiWindow *child(const char *part) {
    for (ImGuiWindow *w : GImGui->Windows) if (w->WasActive && strstr(w->Name, part)) return w;
    return NULL;
}
static void frame(ImGuiKey key = ImGuiKey_None) {
    ImGuiIO &io = ImGui::GetIO();
    for (int i = 0; i < (key ? 3 : 1); i++) {   // down, up, settled
        if (key && i < 2) io.AddKeyEvent(key, i == 0);
        io.DeltaTime = 1 / 60.0f;
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0)), ImGui::SetNextWindowSize(ImVec2(width, 820));
        ImGui::Begin("menu", NULL, ImGuiWindowFlags_NoDecoration);
        ImGui::Button("tabs"), tabs_id = ImGui::GetItemID();
        credits_page(1, 50);
        ImGui::Button("continue"), continue_id = ImGui::GetItemID();
        ImGui::End();
        ImGui::Render();
    }
}
// Nothing drawn past the text's own right edge (up to the scroll bar, which is drawn there).
static bool fits_across(const ImGuiWindow *w) {
    for (const ImDrawVert &v : w->DrawList->VtxBuffer)
        if (v.pos.x > w->ContentRegionRect.Max.x + 1 && v.pos.x < w->InnerRect.Max.x - 1) return false;
    return w->DrawList->VtxBuffer.Size > 40;
}
static bool cursor_seen(void) {
    const ImGuiWindow *w = child("##people");
    const ImRect r = ImGui::WindowRectRelToAbs(GImGui->NavWindow, GImGui->NavWindow->NavRectRel[0]);
    return GImGui->NavWindow == w && r.Min.y >= w->InnerRect.Min.y - 1 && r.Max.y <= w->InnerRect.Max.y + 1;
}

// How many of the text's corners are in the dim color, at this version of the game.
static int dim(const char *version) {
    strcpy(rt_port_version, version);
    frame();
    int n = 0;
    for (const ImDrawVert &v : child("##credit")->DrawList->VtxBuffer) n += v.col == IM_COL32(140, 158, 170, 255);
    return n;
}

// Opened on a person (What's new's cards): their row has the cursor and is in view, their text shows; the next time the first.
static void check_open(void) {
    CreditPerson p;
    int row = 0;
    for (; credit_collaborator(row, &p); row++) WANT(credits_page_row(p.name) == row, "%s is row %d", p.name, row);
    int last = row - 1;
    int two_names = 0;
    for (int i = 0; credit_contributor(i, &p); i++) {
        WANT(credits_page_row(p.name) == ++last, "%s is row %d", p.name, last);
        if (!p.github) continue;
        two_names++;
        WANT(credits_page_row(p.github) == last, "%s is row %d too", p.github, last);
    }
    WANT(two_names, "somebody goes by another name");
    WANT(credits_page_row("nobody") == -1, "nobody has no row");
    first = true, frame(), frame(), frame(), frame();
    const ImGuiID top = GImGui->NavId;
    const int rows[] = {last, row, last / 2};
    for (int to : rows) {
        ImGui::SetScrollY(child("##credit"), 200), frame();
        credits_page_open(to), first = true;
        frame(), frame(), frame(), frame();
        WANT(cursor_seen() && GImGui->NavId != top, "opened on row %d: the cursor is there and in view", to);
        WANT(child("##credit")->Scroll.y == 0, "opened on row %d: its text starts at the top", to);
        for (int i = 0; i < to; i++) frame(ImGuiKey_UpArrow);
        WANT(GImGui->NavId == top, "row %d is %d up from the first", to, to);
    }
    credits_page_open(last), first = true, frame(), frame(), frame(), frame();
    first = true, frame(), frame(), frame(), frame();
    WANT(GImGui->NavId == top && child("##people")->Scroll.y == 0, "the next opening is on the first row");
    credits_page_open(last);
    for (int i = 0; i < 10; i++) frame();   // another tab was chosen instead
    first = true, frame(), frame(), frame(), frame();
    WANT(GImGui->NavId == top, "a row asked for long ago is not opened on");
    // the running minor version's items are lit, its patches' too, whatever the build adds to the number
    const int all = dim("9.9.0"), lit = dim("0.1.0");   // the first person has items of 0.1.x
    WANT(lit < all, "items of this minor version are lit (%d of %d dim)", lit, all);
    WANT(dim("0.1.99+abc") == lit && dim("0.1.3-rc1") == lit, "every patch lights the same");
    WANT(dim("0.10.0") == all && dim("") == all && dim("0.1") == all, "0.10 is not 0.1");
    dim("9.9.0");
}

static void check(void) {
    CreditPerson p;
    int people = 0, tall = 0;
    for (int i = 0; credit_collaborator(i, &p); i++) people++;
    for (int i = 0; credit_contributor(i, &p); i++) people++;
    first = true;
    frame(), frame(), frame();
    WANT(cursor_seen(), "opening the tab puts the cursor in the list");
    ImGuiWindow *list = child("##people"), *text = child("##credit");
    WANT(list->Scroll.y == 0, "the heading over the first row shows");

    // TechnoOerba, the second: longer than the pane; Page Down scrolls it, and the cursor stays
    frame(ImGuiKey_DownArrow);
    WANT(credits_page_scrolls(), "a long text can scroll");
    const ImGuiID at = GImGui->NavId;
    frame(ImGuiKey_PageDown), frame();
    WANT(text->Scroll.y > 300 && GImGui->NavId == at, "Page Down scrolls the text (%g), not the list", text->Scroll.y);
    frame(ImGuiKey_RightArrow), frame(ImGuiKey_LeftArrow);
    WANT(GImGui->NavId == at, "left and right stay on the row");
    frame(ImGuiKey_DownArrow), frame();
    WANT(text->Scroll.y == 0, "the next person starts at the top");
    frame(ImGuiKey_UpArrow), frame(ImGuiKey_UpArrow);

    int rows = 1;
    for (ImGuiID last = GImGui->NavId; rows < 200; last = GImGui->NavId, rows++) {
        frame(ImGuiKey_DownArrow), frame();
        if (GImGui->NavId == last || GImGui->NavId == continue_id) break;
        WANT(cursor_seen(), "row %d is in view", rows);
        WANT(fits_across(text), "row %d: the text fits across", rows);
        width = 560, frame(), frame();
        WANT(fits_across(text), "row %d: the text fits across a narrow pane", rows);
        width = 1400, frame(), frame();
        if (rows == people) {   // Mod authors: read and empty says nothing, not reached and not read yet say so
            const struct { int state, count, loading, unreachable; } libs[] = {{1, 0, 0, 0}, {-1, 0, 0, 1}, {0, 0, 1, 0}, {1, 3, 0, 0}};
            for (const auto &lib : libs) {
                lib_state = lib.state, lib_count = lib.count;
                said_loading = said_unreachable = 0;
                frame();
                WANT(said_loading == lib.loading && said_unreachable == lib.unreachable, "the library in state %d with %d: loading %d, unreachable %d",
                     lib.state, lib.count, said_loading, said_unreachable);
            }
        }
        if (credits_page_scrolls()) {
            tall++;
            for (float y = -1; text->Scroll.y != y;) {   // to its end, a page at a time
                y = text->Scroll.y;
                frame(ImGuiKey_PageDown), frame();
                WANT(fits_across(text), "row %d: the text fits across at %g", rows, text->Scroll.y);
            }
        }
    }
    WANT(rows == people + 3, "%d rows, want %d people and 3 thanks", rows, people);
    WANT(tall >= 1 && tall < rows / 2, "%d of the texts scroll", tall);
    WANT(GImGui->NavId == continue_id, "down from the last row leaves the list");
    WANT(!credits_page_scrolls() && text->DrawList->VtxBuffer.Size > 40, "the last row's text still shows");
    frame(ImGuiKey_UpArrow), frame();
    WANT(cursor_seen(), "up comes back to the list");
    for (int i = 0; i < rows; i++) frame(ImGuiKey_UpArrow);
    WANT(GImGui->NavId == tabs_id, "up from the first row goes to the tabs");
    WANT(list->Scroll.y == 0, "the top of the list shows");

    // from the tabs, Page Down is the text's too; a window over the menu keeps it for itself
    frame(ImGuiKey_PageDown), frame();
    const float down = text->Scroll.y;
    WANT(down > 100 && GImGui->NavId == tabs_id, "Page Down on the tabs scrolls the text (%g) and the cursor stays", down);
    covered = true;
    frame(ImGuiKey_PageUp), frame();
    covered = false;
    WANT(text->Scroll.y == down, "a window over the menu: the text stays");

    // a click on the text leaves the arrow keys with the list
    frame(ImGuiKey_DownArrow), frame();
    const ImGuiID row = GImGui->NavId;
    ImGuiIO &io = ImGui::GetIO();
    ImGui::SetScrollY(list, 200), frame(), frame();
    io.AddMousePosEvent(900, 400), frame();
    io.AddMouseButtonEvent(0, true), frame();
    io.AddMouseButtonEvent(0, false), frame();
    io.AddMousePosEvent(-1000, -1000), frame(), frame(), frame();
    WANT(list->Scroll.y > 100, "a click on the text leaves the list where it was scrolled to (%g)", list->Scroll.y);
    frame(ImGuiKey_DownArrow), frame();
    WANT(GImGui->NavWindow == list && GImGui->NavId && GImGui->NavId != row, "after a click on the text, down goes to the next row");

    // opened again: both sides start at the top, also on the row they were left on
    frame(ImGuiKey_UpArrow), frame();
    WANT(GImGui->NavId == row, "up comes back to the first row");
    frame(ImGuiKey_PageDown), frame();
    ImGui::SetScrollY(list, 200), frame(), frame();
    WANT(text->Scroll.y > 100 && list->Scroll.y > 100, "both are scrolled down");
    first = true;
    frame(), frame(), frame();
    WANT(text->Scroll.y == 0 && list->Scroll.y == 0, "opening the tab again starts at the top (text %g, list %g)", text->Scroll.y, list->Scroll.y);
}

int main() {
    ImGui::CreateContext();
    menu_nav_setup();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1400, 820), io.IniFilename = NULL;
    ImFontConfig cfg;
    cfg.SizePixels = 24;
    io.Fonts->AddFontDefault(&cfg);
    unsigned char *px;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    frame(), frame(), frame();   // a new window takes the cursor itself (the menu stops that, opt_keep_cursor)
    check();
    check_open();
    game_look = true;
    check();
    check_open();
    return fails != 0;
}
