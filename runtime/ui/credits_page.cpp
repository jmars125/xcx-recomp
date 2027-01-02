// The F1 menu's Credits tab (ui/credits_page.h): the collaborators, the contributors and the other thanks as a list, and
// beside it what the selected one did: by topic, each with the release it first came in (lit for the minor version that is
// running, patches included: who is at it now), then the earlier work that
// something else has replaced since (credits.h, runtime/credits.inc; in English in every menu language). Up and down go through
// the list; the right stick, Page Up / Page Down and the wheel scroll a text longer than its pane.
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "imgui.h"
#include "imgui_internal.h"   // SetFocusID, NavCursorVisible

#include "ui/credits_page.h"
#include "ui/menu_look.h"
#include "ui/option_rows.h"
#include "ui/update_ui.h"

extern "C" {
#include "credits.h"
#include "mod_library.h"
#include "ui_text.h"
extern const char rt_port_version[];   // host.h
}

static const ImU32 kDim = IM_COL32(140, 158, 170, 255);       // older versions, what came after, notes
static const ImU32 kEarlier = IM_COL32(185, 196, 206, 255);   // work that is no longer there
static ImU32 label_color(void) { return look::on() ? look::kLabel : IM_COL32(90, 220, 245, 255); }
static ImU32 text_color(void) { return look::on() ? look::kText : IM_COL32(230, 242, 250, 255); }

static int g_sel;            // the row whose text shows; kept while the cursor is on the tabs or the bottom buttons
static int g_open_at, g_open_frame;   // the row the tab opens on next, asked for in this frame (credits_page_open)
static bool g_scrolls;

bool credits_page_scrolls(void) { return g_scrolls; }
void credits_page_open(int row) { g_open_at = row, g_open_frame = ImGui::GetFrameCount(); }

int credits_page_row(const char *name) {
    CreditPerson p;
    int row = 0;
    int (*const groups[])(int, CreditPerson *) = {credit_collaborator, credit_contributor};
    for (auto at : groups)
        for (int i = 0; at(i, &p); i++, row++)
            if (!strcmp(p.name, name) || (p.github && !strcmp(p.github, name))) return row;
    return -1;
}

// ---- the right side

static float unit(void) { return ImGui::GetFontSize(); }

// A version's color: lit when it is of the minor version that is running (0.4.0 and 0.4.1 in any 0.4).
static ImU32 version_color(const char *version) {
    const char *dot = strchr(rt_port_version, '.');
    dot = dot ? strchr(dot + 1, '.') : NULL;
    return dot && !strncmp(version, rt_port_version, (size_t)(dot + 1 - rt_port_version)) ? label_color() : kDim;
}

// A paragraph size pixels high, and after its last word, smaller and in the color tail_col, tail (NULL: none). Where the tail doesn't fit on
// the last line, the last word goes to the next one with it.
static void paragraph(const char *text, const char *tail, float size, ImU32 col, ImU32 tail_col = kDim) {
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float width = fmaxf(ImGui::GetContentRegionAvail().x, size);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (!tail) {   // the menu's own words too: these break between Chinese, Japanese and Korean characters
        ImGui::Dummy(ImVec2(width, look::draw_wrapped(dl, o, width, size, col, text)));
        return;
    }
    ImFont *font = ImGui::GetFont();
    const float line = roundf(size * 1.25f), small = size * 0.8f, gap = size * 0.6f;
    const float tw = font->CalcTextSizeA(small, FLT_MAX, 0, tail).x;
    float y = o.y, end = 0;
    for (const char *s = text, *stop = text + strlen(text); s < stop; y += line) {
        const char *e = font->CalcWordWrapPositionA(size / font->FontSize, s, stop, width);
        end = font->CalcTextSizeA(size, FLT_MAX, 0, s, e).x;
        if (e == stop && end + gap + tw > width) {
            const char *word = e;
            while (word > s && word[-1] != ' ') word--;
            if (word > s) e = word;
        }
        dl->AddText(font, size, ImVec2(o.x, y), col, s, e);
        for (s = e; *s == ' ';) s++;
    }
    if (end + gap + tw <= width) y -= line, end += gap;
    else end = 0;
    dl->AddText(font, small, ImVec2(o.x + end, y + (size - small) * 0.8f), tail_col, tail);
    ImGui::Dummy(ImVec2(width, y + line - o.y));
}

static void space(float fonts) { ImGui::Dummy(ImVec2(0, roundf(unit() * fonts))); }

static void heading(const char *text) {
    space(0.7f);
    paragraph(text, NULL, unit() * 0.95f, label_color());
    space(0.15f);
}

static void title(const char *name, const char *note) {
    paragraph(name, NULL, unit() * 1.3f, text_color());
    if (!note) return;
    space(0.15f);
    paragraph(note, NULL, unit() * 0.85f, kDim);
}

static void person(const CreditPerson *p) {
    char github[80];
    if (p->github) snprintf(github, sizeof github, "%s on GitHub", p->github);
    title(p->name, p->github ? github : NULL);
    bool earlier = false;
    CreditDetail d;
    for (int i = 0; credit_detail(p, i, &d); i++) {
        if (d.kind == CREDIT_KIND_TOPIC) {
            heading(d.text);
            continue;
        }
        if (d.kind == CREDIT_KIND_ITEM) {
            paragraph(d.text, d.version, unit(), text_color(), version_color(d.version));
        } else {
            if (!earlier) heading(menu_text(UI_CREDITS_EARLIER));
            earlier = true;
            paragraph(d.text, d.version, unit(), kEarlier);
            paragraph(d.after, NULL, unit() * 0.85f, kDim);
        }
        space(0.3f);
    }
}

// The mod library's authors (runtime/mod_library.c, modlib_authors), each with their mods' names ("A, B and C"), in the
// library's order; a line while the list is read, or when it can't be.
static void mod_authors(const ModLibAuthors &list) {
    title(menu_text(UI_CREDITS_MOD_AUTHORS), list.count ? menu_text(UI_CREDITS_MODS_NOTE) : list.state < 0 ? menu_text(UI_CREDITS_MODS_UNREACHABLE)
                                                 : !list.state ? menu_text(UI_MODS_LOADING) : NULL);   // read, and nobody in it
    for (int i = 0; i < list.count; i++) {
        const char *author = list.rows[i].author;
        int seen = 0, total = 0, done = 0;
        for (int k = 0; k < i && !seen; k++) seen = !strcmp(list.rows[k].author, author);
        if (seen) continue;
        for (int k = i; k < list.count; k++) total += !strcmp(list.rows[k].author, author);
        heading(author);
        static char names[MODLIB_AUTHORS * (sizeof list.rows[0].name + 16)];   // every name the list can hold
        size_t used = 0;
        for (int k = i; k < list.count; k++) {
            if (strcmp(list.rows[k].author, author)) continue;
            const char *sep = !done ? "" : done == total - 1 ? menu_text(UI_CREDIT_AND) : menu_text(UI_CREDIT_SEP);
            used += (size_t)snprintf(names + used, sizeof names - used, "%s%s", sep, list.rows[k].name);
            done++;
        }
        paragraph(names, NULL, unit(), text_color());
    }
}

static void built_on(void) {
    title(menu_text(UI_CREDITS_BUILT_ON), menu_text(UI_CREDITS_BUILT_ON_NOTE));
    const char *project, *by, *what;
    for (int i = 0; credit_project(i, &project, &by, &what); i++) {
        char name[160];
        snprintf(name, sizeof name, "%s by %s", project, by);
        heading(name);
        paragraph(what, NULL, unit(), text_color());
    }
}

// The cheat list's authors, as the Cheats tab names them.
static void cheat_codes(void) {
    title(menu_text(UI_CREDITS_CHEATS), NULL);
    space(0.5f);
    paragraph(menu_text(UI_CHEATS_CREDITS), NULL, unit(), text_color());
}

// ---- the list

struct List {
    float scale;
    int take;          // the row that takes the cursor (the tab was just opened), -1: none
    int reveal;        // the row to scroll to, -1: none
    int rows, cursor;  // drawn so far; the one with the cursor, -1: none
};

// The list's next row; selects it when the cursor comes to it or it is clicked. True when it is the one whose text shows.
static bool row(List *l, const char *name) {
    const int at = l->rows++;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    // whole pixels, as option_rows.cpp's rows, so a row scrolled to the end isn't cut
    const float fs = unit(), w = ImGui::GetContentRegionAvail().x, h = floorf(fs * 1.9f);
    ImGui::PushID(at);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));   // the row's own border shows the cursor
    const bool clicked = ImGui::InvisibleButton("##row", ImVec2(w, h), ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    if (l->reveal == at) ImGui::SetScrollHereY(0.5f);
    if (l->take == at) {
        ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
        ImGui::SetNavCursorVisible(true);
    }
    const bool on = ImGui::IsItemFocused(), hov = ImGui::IsItemHovered(), foc = on && GImGui->NavCursorVisible;
    if (on) {
        l->cursor = at;
        // left and right have nowhere to go
        static const ImGuiKey keys[] = {ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight, ImGuiKey_LeftArrow, ImGuiKey_RightArrow};
        for (ImGuiKey k : keys) ImGui::SetKeyOwner(k, ImGui::GetItemID());
    }
    if (on || clicked) g_sel = at;
    const bool sel = g_sel == at;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 e(p.x + w, p.y + h);
    if (look::on()) {
        const float cut = roundf(10 * l->scale);
        if (sel && !foc) look::plate(dl, p, e, cut, look::kCursor);   // the cursor is elsewhere: its fill without the rim
        else look::row_plate(dl, p, e, cut, l->scale, foc, hov);
    } else {
        const float r = 9 * l->scale;
        dl->AddRectFilled(p, e, sel || hov ? IM_COL32(255, 255, 255, 22) : IM_COL32(0, 0, 0, 40), r);
        dl->AddRect(p, e, foc ? label_color() : sel ? IM_COL32(90, 220, 245, 120) : IM_COL32(255, 255, 255, 38), r, 0, foc ? 2.0f : 1.0f);
    }
    // a name too long for the list is drawn smaller
    const float pad = roundf(16 * l->scale), room = w - pad * 2, tw = ImGui::CalcTextSize(name).x, size = tw > room ? fs * room / tw : fs;
    dl->AddText(ImGui::GetFont(), size, ImVec2(p.x + pad, roundf(p.y + (h - size) * 0.5f)), text_color(), name);
    ImGui::PopID();
    return sel;
}

void credits_page(float scale, float bottom) {
    static ModLibAuthors authors;
    modlib_authors(&authors);
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float height = avail.y - bottom;
    const bool opened = opt_take_focus_first();
    // the row it opens on is scrolled to for two frames more: a list drawn for the first time has no height yet
    static int open_at, open_frames;
    // asked for longer ago, it was for an opening that another tab or the closing menu took
    if (opened) open_at = ImGui::GetFrameCount() - g_open_frame <= 5 ? g_open_at : 0, open_frames = 3, g_open_at = 0;
    List l = {scale, opened ? open_at : -1, open_frames > 0 && open_at ? open_at : -1, 0, -1};
    if (open_frames) open_frames--;
    static ImGuiWindow *text;   // the right side, once it was drawn
    static int was_cursor, was_shown;   // in the last frame drawn; -1: the tab was just opened, and both sides start at the top
    if (opened) g_sel = open_at, was_cursor = was_shown = -1;
    const bool covered = upd_ui_window_up();   // that window scrolls with the same keys
    if (!covered) {   // Page Up / Page Down are the text's (notes_scroll), wherever the cursor is
        ImGui::SetKeyOwner(ImGuiKey_PageUp, ImHashStr("##credit"));
        ImGui::SetKeyOwner(ImGuiKey_PageDown, ImHashStr("##credit"));
    }

    // what shows on the right: a person, or one of the rows under them
    enum { NOBODY, PERSON, MOD_AUTHORS, BUILT_ON, CHEAT_CODES } show = NOBODY;
    CreditPerson p, shown = {};
    ImGui::BeginChild("##people", ImVec2(floorf(avail.x * 0.27f), height), ImGuiChildFlags_NavFlattened);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, roundf(5 * scale)));
    const struct { UiTextId name; int (*at)(int, CreditPerson *); } groups[] = {
        {UI_CREDITS_COLLABORATORS, credit_collaborator}, {UI_CREDITS_CONTRIBUTORS, credit_contributor}};
    for (const auto &g : groups) {
        opt_group(g.name);
        for (int i = 0; g.at(i, &p); i++)
            if (row(&l, p.name)) show = PERSON, shown = p;
    }
    opt_group(UI_CREDITS_THANKS);
    if (row(&l, menu_text(UI_CREDITS_MOD_AUTHORS))) show = MOD_AUTHORS;
    if (row(&l, menu_text(UI_CREDITS_BUILT_ON))) show = BUILT_ON;
    if (row(&l, menu_text(UI_CREDITS_CHEATS))) show = CHEAT_CODES;
    ImGui::PopStyleVar();
    // arriving on the first or last row scrolls the whole way, so the heading over the first one shows
    if (l.cursor >= 0 && l.cursor != was_cursor) {
        if (!l.cursor) ImGui::SetScrollY(0);
        else if (l.cursor == l.rows - 1) ImGui::SetScrollY(ImGui::GetScrollMaxY());
    }
    const bool text_focus = text && GImGui->NavWindow == text;   // by a click: the cursor comes back to its row then, it does not arrive
    if (!text_focus) was_cursor = l.cursor;
    ImGuiWindow *people = ImGui::GetCurrentWindow();
    ImGui::EndChild();

    ImGui::SameLine(0, 0);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float gap = roundf(24 * scale);
    ImGui::GetWindowDrawList()->AddLine(ImVec2(at.x + gap * 0.5f, at.y), ImVec2(at.x + gap * 0.5f, at.y + height),
                                        look::on() ? IM_COL32(126, 219, 229, 50) : IM_COL32(90, 220, 245, 110), 1.0f);
    ImGui::SetCursorScreenPos(ImVec2(at.x + gap, at.y));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(roundf(18 * scale), roundf(8 * scale)));
    ImGui::BeginChild("##credit", ImVec2(0, height), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));   // space() sets the lines apart
    if (was_shown != g_sel) ImGui::SetScrollY(0);
    else if (!covered) notes_scroll(height);
    was_shown = g_sel;
    switch (show) {
    case PERSON: person(&shown); break;
    case MOD_AUTHORS: mod_authors(authors); break;
    case BUILT_ON: built_on(); break;
    case CHEAT_CODES: cheat_codes(); break;
    case NOBODY: break;
    }
    ImGui::PopStyleVar();
    g_scrolls = ImGui::GetScrollMaxY() > 0;
    text = ImGui::GetCurrentWindow();
    ImGui::EndChild();
    if (text_focus) ImGui::FocusWindow(people);   // the text takes no keys: up and down go on from the list
}
