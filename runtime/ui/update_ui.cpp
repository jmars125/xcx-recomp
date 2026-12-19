// In-game updates, the screens: ui/update_ui.h says what each piece is. The data comes from runtime/update_check.c as
// snapshots (upd_status); the notes are drawn by ui/notes_md.cpp.
#include "ui/update_ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <string>

#include "imgui_internal.h"   // NavCursorVisible
#include "ui/menu_look.h"
#include "ui/notes_md.h"

extern "C" {
#include "platform/platform.h"
#include "romfs_mods.h"
#include "ui_text.h"
#include "update_check.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

namespace {

constexpr ImU32 kMint = IM_COL32(96, 214, 150, 255);    // a newer release (the mock-ups' "0.2.1 · 143 MB")
constexpr ImU32 kAmber = IM_COL32(240, 178, 70, 255);   // a release marked critical
constexpr ImU32 kDim = IM_COL32(159, 176, 191, 255);    // today's version text in the title strip
constexpr const char *kReleases = "https://github.com/" UPD_REPO "/releases/tag/";
// The title card's time on screen, from its first drawn frame: 12 s and 720 drawn frames, whichever ends later. A title
// screen that stutters while it loads (shaders compiling) draws few frames in those seconds, and the card stays
// until it has really been seen.
constexpr float kCardSecs = 12.0f;
constexpr int kCardFrames = 720;
// After the title screen's files are read, the card waits this long: the scene behind it is still loading, and the
// check (a local list in tests) can be done before anything shows.
constexpr uint64_t kCardDelayMs = 4000;
constexpr uint64_t kCardLookMs = 90000;                 // after the title shows, how long the card waits for the check

bool g_window;               // the update window is up
bool g_status;               // the status window is up (nothing newer: up to date, the last failure, or off)
bool g_status_new;           // it opens this frame: Check now takes the cursor
bool g_window_new;           // it opens this frame: its first button takes the cursor
bool g_notes_top;            // the notes start at the top again (each opening)
bool g_menu_was_open;
int g_title_seen = -1;       // at the title screen (not a menu Load) as last seen
uint64_t g_title_at_ms;      // when the title screen showed (0: not at the title)
uint64_t g_next_look_ms;     // the card's next look at the snapshot while it waits for the check
bool g_card_done;            // this title visit's card was decided (shown, or nothing to show)
uint64_t g_card_at_ms;       // when the card was decided (0: not up)
uint64_t g_card_drawn_ms;    // its first drawn frame (0: not drawn yet); its time on screen counts from here
int g_card_frames;           // frames it was drawn in
char g_card_version[32], g_card_name[96];
bool g_card_critical;
bool g_card_name_checked;    // the release title's glyphs were looked for in the font (it is dropped when any is missing)

// The snapshot when a newer release is out and not skipped, else NULL. st keeps the snapshot's storage.
// The snapshot of this frame: upd_status once per overlay frame (upd_ui_tick starts a new one), whoever asks first.
UpdStatus g_st;
bool g_st_fresh;
const UpdStatus &frame_status(void) {
    if (!g_st_fresh) g_st = upd_status(), g_st_fresh = true;
    return g_st;
}

const UpdRelease *newest(UpdStatus &st) {
    st = frame_status();
    return st.state == UPD_AVAILABLE && st.count > 0 && st.newer ? &st.newer[0] : nullptr;
}

void open_window(const char *why) {
    if (g_window) return;
    g_status = false;
    g_window = g_window_new = g_notes_top = true;
    rt_log("update: window opened (%s)", why);
}

void open_status(const char *why) {
    if (g_window || g_status) return;
    g_status = g_status_new = true;
    rt_log("update: status window opened (%s)", why);
}

// The release's download for this system: its size for the window's New row (0 when the release has none).
uint64_t asset_size(const UpdRelease *r) {
    for (int i = 0; i < r->asset_count; i++) {
        const char *n = r->assets[i].name;
#ifdef _WIN32
        if (strstr(n, "windows") && strstr(n, ".zip")) return r->assets[i].size;
#else
        if (strstr(n, ".AppImage")) return r->assets[i].size;
#endif
    }
    return 0;
}

// The notes of every release since the installed one, as one Markdown text: the newest's body, then under "Also
// since your version" each older one's under its version.
std::string notes_of(const UpdStatus &st) {
    std::string md;
    for (int i = 0; i < st.count; i++) {
        const UpdRelease &r = st.newer[i];
        if (i == 1) md += "\n\n## " + std::string(menu_text(UI_UPD_ALSO_SINCE)) + "\n\n";
        if (i >= 1) md += "#### " + std::string(r.version) + (r.name[0] && strcmp(r.name, r.tag) && strcmp(r.name, r.version) ? std::string(" · ") + r.name : "") + "\n";
        md += r.notes && *r.notes ? r.notes : menu_text(UI_UPD_NO_NOTES);
        md += "\n\n";
    }
    return md;
}

void hint(ImDrawList *dl, float &x, float cy, const char *cap, bool round, UiTextId word, float scale) {
    x += look::cap(dl, x, cy, cap, scale, round) + roundf(6 * scale);
    const char *t = menu_text(word);
    dl->AddText(ImVec2(x, roundf(cy - ImGui::GetFontSize() * 0.5f)), look::kText, t);
    x += ImGui::CalcTextSize(t).x + roundf(22 * scale);
}

void skip(const UpdRelease *r) {
    rt_log("update: %s skipped", r->tag);
    upd_skip(r->tag);
    g_window = false;
}

void release_page(const UpdRelease *r) {
    char url[160];
    snprintf(url, sizeof url, "%s%s", kReleases, r->tag);
    int ok = plat_open_url(url);
    rt_log("update: release page %s%s", url, ok ? "" : ": could not start the browser");
}

}   // namespace

// ---- the title screen: the day's check and the card

void upd_ui_tick(bool menu_open) {
    g_st_fresh = false;   // a new frame: the next question reads a new snapshot
    // At the title screen, but not during the F1 menu's Load, which sets the title bit too until the world is read again
    // (romfs_mods_load_started): a Load is no visit to the title screen. Not romfs_game_in_world: the title screen's
    // own scene reads world files and counts as in the world.
    int title = romfs_mods_at_title() && !romfs_mods_menu_loading();
    uint64_t now = plat_now_ms();
    if (title != g_title_seen) {
        g_title_seen = title;
        if (title) {   // the title shows (at boot, after Return to Title): the check runs here if it is due
            g_title_at_ms = now, g_next_look_ms = now + kCardDelayMs, g_card_done = false;
            upd_title_screen();
        } else {       // into the world: no card there, ever
            g_title_at_ms = 0, g_card_at_ms = 0, g_card_done = true;
        }
    }
    if (menu_open && !g_menu_was_open && g_card_at_ms) {   // F1 while the card is up: it shows what's new
        g_card_at_ms = 0;
        open_window("from the title card");
    }
    if (!menu_open && g_menu_was_open) g_window = g_status = false;
    g_menu_was_open = menu_open;
    bool card_over = g_card_drawn_ms && now - g_card_drawn_ms > (uint64_t)(kCardSecs * 1000) && g_card_frames >= kCardFrames;
    if (g_card_at_ms && card_over) g_card_at_ms = 0;
    if (!title || g_card_done || menu_open || now < g_next_look_ms) return;
    g_next_look_ms = now + 500;
    UpdStatus st;
    const UpdRelease *r = newest(st);
    if (r) {
        g_card_done = true;
        if (!upd_card_due(r->tag)) return;   // once per release
        upd_card_shown(r->tag);
        snprintf(g_card_version, sizeof g_card_version, "%s", r->version);
        // the release's title as the card's second line when it says more than the version ("Faster area loads")
        bool says_more = r->name[0] && !strstr(r->name, r->version);
        snprintf(g_card_name, sizeof g_card_name, "%s", says_more ? r->name : "");
        g_card_critical = st.critical != nullptr;   // any release since the installed one
        g_card_name_checked = false;
        g_card_at_ms = now;
        g_card_drawn_ms = 0, g_card_frames = 0;
        rt_log("update: title card for %s", r->tag);
    } else if (st.state == UPD_OFF || st.state == UPD_LAUNCHER || now - g_title_at_ms > kCardLookMs) {
        g_card_done = true;   // nothing to say this visit (a check still running past the wait shows in F1 only)
    }
}

bool upd_ui_live(void) { return g_card_at_ms != 0; }

// The card in the notice look of the mod toasts: panel (6, 12,
// 26) at 232, flush left, slanted right end, top 33 px per 720 lines; sliding in, fading out. A framed up arrow, the
// version line, the release's title (or "Important fix"), and "Press F1 to see what's new" (on a pad, Minus and Plus,
// the pad's way into the menu: docs/controls.md); the kind label at the top right in mint (amber when a release since
// the installed one is marked critical). In the game's language: it is drawn over the game (ui_text).
void upd_ui_card(ImDrawList *dl, float X, float Y, float H, bool pad) {
    if (!g_card_at_ms) return;
    if (!g_card_drawn_ms) g_card_drawn_ms = plat_now_ms();
    g_card_frames++;
    // its age on screen: the time, or the frames drawn when fewer (kCardFrames), so it slides and fades in view
    const float secs = (float)(plat_now_ms() - g_card_drawn_ms) / 1000.0f;
    const float s = fminf(secs, kCardSecs * (float)g_card_frames / (float)kCardFrames);
    if (s < 0 || s > kCardSecs) return;
    const float u = H / 720.0f, scale = H / 1080.0f;
    ImFont *f = ImGui::GetFont();
    if (!g_card_name_checked) {   // the release's title is GitHub's text, in any script: shown only when the font has
        g_card_name_checked = true;   // every glyph (the atlas holds our own card text in the game's language only)
        for (const char *c = g_card_name; *c;) {
            unsigned int cp = 0;
            c += ImTextCharFromUtf8(&cp, c, NULL);
            if (cp > 0xFFFF || !f->FindGlyphNoFallback((ImWchar)cp)) {
                rt_log("update: the release title has characters the font lacks; the card leaves it out");
                g_card_name[0] = 0;
                break;
            }
        }
    }
    auto width = [&](float sz, const char *t, const char *e = nullptr) { return f->CalcTextSizeA(sz * u, FLT_MAX, 0, t, e).x; };
    const ImU32 accent = g_card_critical ? kAmber : kMint;
    char title[128];
    snprintf(title, sizeof title, ui_text(UI_UPD_CARD_TITLE), g_card_version);
    const char *line2 = g_card_critical ? ui_text(UI_UPD_CARD_IMPORTANT) : g_card_name;
    const char *press = ui_text(UI_UPD_CARD_PRESS), *mark = strstr(press, "%s");
    const char *kind = ui_text(UI_UPD_CARD_KIND);
    const float capgap = roundf(3 * scale);
    const float capw = pad ? look::cap_width("-", scale, true) + capgap + look::cap_width("+", scale, true)
                           : look::cap_width("F1", scale, false);
    const float pressw = mark ? width(12, press, mark) + 5 * u + capw + 5 * u + width(12, mark + 2) : width(12, press);
    const float icon = 44 * u, tx = 16 * u + icon + 16 * u;
    const float body = fmaxf(fmaxf(width(16, title) + 18 * u + width(11, kind), width(13, line2)), pressw);
    const float w = fmaxf(320 * u, tx + body + 20 * u);
    const float h = (*line2 ? 76 : 58) * u, sl = 20 * u;
    const float slide = s < 0.25f ? 1 - s / 0.25f : 0, al = s > kCardSecs - 0.5f ? (kCardSecs - s) / 0.5f : 1.0f;
    const float x0 = X - slide * (w + sl), y0 = Y + 33 * u;
    auto fade = [&](ImU32 c) { return (c & ~IM_COL32_A_MASK) | ((ImU32)(((c >> IM_COL32_A_SHIFT) & 0xFF) * al) << IM_COL32_A_SHIFT); };
    const ImVec2 q[4] = {{x0, y0}, {x0 + w + sl, y0}, {x0 + w, y0 + h}, {x0, y0 + h}};
    dl->AddConvexPolyFilled(q, 4, IM_COL32(6, 12, 26, (int)(232 * al)));
    // the icon: a square frame with an up arrow
    const ImVec2 ia(x0 + 16 * u, y0 + (h - icon) * 0.5f), ib(ia.x + icon, ia.y + icon);
    dl->AddRect(ia, ib, fade(IM_COL32(126, 219, 229, 140)), 0, 0, fmaxf(u, 1.0f));
    const float cx = (ia.x + ib.x) * 0.5f, t = fmaxf(2 * u, 1.5f);
    dl->AddLine(ImVec2(cx, ia.y + icon * 0.24f), ImVec2(cx, ia.y + icon * 0.78f), fade(accent), t);
    dl->AddLine(ImVec2(cx - icon * 0.18f, ia.y + icon * 0.42f), ImVec2(cx, ia.y + icon * 0.24f), fade(accent), t);
    dl->AddLine(ImVec2(cx + icon * 0.18f, ia.y + icon * 0.42f), ImVec2(cx, ia.y + icon * 0.24f), fade(accent), t);
    float y = y0 + 9 * u;
    dl->AddText(f, 16 * u, ImVec2(x0 + tx, y), fade(IM_COL32(232, 246, 255, 255)), title);
    dl->AddText(f, 11 * u, ImVec2(x0 + w - 4 * u - width(11, kind), y0 + 9 * u), fade(accent), kind);
    y += 22 * u;
    if (*line2) {
        dl->AddText(f, 13 * u, ImVec2(x0 + tx, y), fade(g_card_critical ? kAmber : IM_COL32(200, 212, 224, 255)), line2);
        y += 20 * u;
    }
    const ImU32 dim = fade(IM_COL32(170, 182, 200, 255));
    float x = x0 + tx;
    if (mark) {
        dl->AddText(f, 12 * u, ImVec2(x, y), dim, press, mark);
        x += width(12, press, mark) + 5 * u;
        if (al > 0.5f && pad) {
            float cx = x + look::cap(dl, x, y + 8 * u, "-", scale, true) + capgap;
            look::cap(dl, cx, y + 8 * u, "+", scale, true);
        } else if (al > 0.5f) {
            look::cap(dl, x, y + 8 * u, "F1", scale, false);
        }
        x += capw + 5 * u;
        dl->AddText(f, 12 * u, ImVec2(x, y), dim, mark + 2);
    } else {
        dl->AddText(f, 12 * u, ImVec2(x, y), dim, press);
    }
}

// ---- the F1 menu: the plate, its hint and keys

bool upd_ui_see(char *out, size_t n) {
    UpdStatus st;
    const UpdRelease *r = newest(st);
    if (!r) return false;
    snprintf(out, n, menu_text(UI_UPD_HINT_SEE), r->version);
    return true;
}

void upd_ui_keys(bool typing) {
    if (g_window || g_status) return;
    if (!ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false) && (typing || !ImGui::IsKeyPressed(ImGuiKey_U, false))) return;
    UpdStatus st;
    const char *key = ImGui::IsKeyPressed(ImGuiKey_U, false) ? "U" : "Y";
    if (newest(st)) open_window(key);
    else if (st.state != UPD_LAUNCHER) open_status(key);   // nothing newer: how the check stands
}

// The plate's texts: the installed version, then what is new. Under RecompLauncher the full version text (menu.cpp
// menu_version: the build hash and the game version support asks for), then RecompLauncher. With nothing newer the full
// version text alone (what is ""), quiet: it opens the status window.
static void plate_texts(const char *version, char *have, size_t hn, char *what, size_t wn, bool *live, bool *critical) {
    UpdStatus st;
    const UpdRelease *r = newest(st);
    *live = *critical = false;
    if (st.state == UPD_LAUNCHER) {
        snprintf(have, hn, "%s", version);
        snprintf(what, wn, "%s", menu_text(UI_UPD_LAUNCHER));
        return;
    }
    if (!r) {
        snprintf(have, hn, "%s", version);
        what[0] = 0;
        return;
    }
    upd_installed(have, hn);
    *critical = st.critical != nullptr;
    snprintf(what, wn, menu_text(*critical ? UI_UPD_PLATE_IMPORTANT : UI_UPD_PLATE_AVAILABLE), r->version);
    *live = true;
}

void upd_ui_plate_game(const char *version, float right, float cy, float fs, float scale, bool pad) {
    char have[128], what[128];
    bool live, critical;
    plate_texts(version, have, sizeof have, what, sizeof what, &live, &critical);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *font = ImGui::GetFont();
    if (!what[0]) {   // nothing newer: today's version text where it was, a plate under the mouse; a click: the status
        const float vw = font->CalcTextSizeA(fs, FLT_MAX, 0, have).x, padx = roundf(10 * scale);
        const float ph = roundf(fs * 1.55f);
        const ImVec2 a(right - vw - padx, roundf(cy - ph * 0.5f)), b(right + padx, a.y + ph);
        ImVec2 keep = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(a);
        if (ImGui::InvisibleButton("##update_plate", ImVec2(b.x - a.x, b.y - a.y))) open_status("click");
        bool hov = ImGui::IsItemHovered();
        ImGui::SetCursorScreenPos(keep);
        if (hov) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            look::plate(dl, a, b, roundf(6 * scale), look::kPlateHover);
        }
        dl->AddText(font, fs, ImVec2(right - vw, roundf(cy - fs * 0.5f)), hov ? look::kText : kDim, have);
        return;
    }
    const char *sep = "  \xC2\xB7  ";
    const float hw = font->CalcTextSizeA(fs, FLT_MAX, 0, have).x, sw = font->CalcTextSizeA(fs, FLT_MAX, 0, sep).x;
    const float ww = font->CalcTextSizeA(fs, FLT_MAX, 0, what).x;
    const float dot = roundf(fs * 0.2f), gap = roundf(8 * scale), padx = roundf(10 * scale);
    const char *cap = pad ? "Y" : "U";
    const float capw = live ? look::cap_width(cap, scale, pad) : 0;
    const float inner = hw + sw + ww + (live ? gap + dot * 2 + gap + capw : 0);
    const float ph = fmaxf(roundf(fs * 1.55f), roundf(ImGui::GetFontSize() * 1.05f) + roundf(4 * scale));   // room for the cap
    const ImVec2 a(right - inner - padx * 2, roundf(cy - ph * 0.5f)), b(right, a.y + ph);
    bool hov = false;
    if (live) {   // the whole plate is a click target (no nav item: Y is the pad's way)
        ImVec2 keep = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(a);
        if (ImGui::InvisibleButton("##update_plate", ImVec2(b.x - a.x, b.y - a.y))) open_window("click");
        hov = ImGui::IsItemHovered();
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::SetCursorScreenPos(keep);
    }
    look::plate(dl, a, b, roundf(6 * scale), hov ? look::kPlateHover : look::kPlate);
    float x = a.x + padx, ty = roundf(cy - fs * 0.5f);
    dl->AddText(font, fs, ImVec2(x, ty), kDim, have);
    x += hw;
    dl->AddText(font, fs, ImVec2(x, ty), kDim, sep);
    x += sw;
    ImU32 col = live ? (critical ? kAmber : look::kText) : kDim;
    dl->AddText(font, fs, ImVec2(x, ty), col, what);
    if (live) dl->AddText(font, fs, ImVec2(x + fmaxf(roundf(0.5f * scale), 1.0f), ty), col, what);   // semibold
    x += ww;
    if (live) {
        x += gap + dot;
        dl->AddCircleFilled(ImVec2(x, cy), dot, critical ? kAmber : kMint, 16);
        x += dot + gap;
        look::cap(dl, x, cy, cap, scale, pad);
    }
}

void upd_ui_plate_classic(const char *version, bool pad) {
    char have[128], what[128];
    bool live, critical;
    plate_texts(version, have, sizeof have, what, sizeof what, &live, &critical);
    if (!what[0]) {   // nothing newer: today's version text; a click opens the status window
        ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - ImGui::CalcTextSize(have).x);
        ImGui::TextDisabled("%s", have);
        if (ImGui::IsItemHovered()) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) open_status("click");
        }
        return;
    }
    char left[160], right[160];
    snprintf(left, sizeof left, "%s \xC2\xB7 ", have);
    snprintf(right, sizeof right, live ? "%s  (%s)" : "%s", what, pad ? "Y" : "U");
    const float w = ImGui::CalcTextSize(left).x + ImGui::CalcTextSize(right).x;
    ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - w);
    ImGui::TextDisabled("%s", left);
    ImGui::SameLine(0, 0);
    if (!live) {
        ImGui::TextDisabled("%s", right);
        return;
    }
    ImGui::TextColored(critical ? ImVec4(0.94f, 0.70f, 0.27f, 1) : ImVec4(0.38f, 0.84f, 0.59f, 1), "%s", right);
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) open_window("click");
    }
}

// ---- the update window

bool upd_ui_window_up(void) { return g_window || g_status; }
bool upd_ui_launcher(void) { return frame_status().state == UPD_LAUNCHER; }

// The notes panel: a scrolled child of the window; the mouse wheel, L / R (Page Up / Page Down) scroll it. Not a nav
// window: the D-pad stays on the buttons.
static void notes_panel(const UpdStatus &st, ImVec2 size, float scale, bool game) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(roundf(20 * scale), roundf(16 * scale)));
    if (game) ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.04f, 0.06f, 0.10f, 0.55f));
    ImGui::BeginChild("##notes", size, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoNav);
    if (g_notes_top) ImGui::SetScrollY(0), g_notes_top = false;
    float step = size.y * 0.8f;
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1) || ImGui::IsKeyPressed(ImGuiKey_PageDown)) ImGui::SetScrollY(ImGui::GetScrollY() + step);
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1) || ImGui::IsKeyPressed(ImGuiKey_PageUp)) ImGui::SetScrollY(ImGui::GetScrollY() - step);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float width = ImGui::GetContentRegionAvail().x;
    const float clip0 = dl->GetClipRectMin().y, clip1 = dl->GetClipRectMax().y;
    ImFont *font = ImGui::GetFont();
    char head[96];
    snprintf(head, sizeof head, menu_text(UI_UPD_NOTES_FOR), st.newer[0].version);
    float hs = ImGui::GetFontSize() * 1.08f;
    ImU32 text = game ? look::kText : ImGui::GetColorU32(ImGuiCol_Text);
    dl->AddText(font, hs, p, text, head);
    dl->AddText(font, hs, ImVec2(p.x + fmaxf(roundf(0.6f * scale), 1.0f), p.y), text, head);
    float y = roundf(hs * 1.5f);
    if (st.critical) {   // which release is the fix: the newest of those marked critical
        char note[256];
        snprintf(note, sizeof note, menu_text(UI_UPD_IMPORTANT_NOTE), st.critical->version);
        dl->AddText(font, ImGui::GetFontSize() * 0.9f, ImVec2(p.x, p.y + y), kAmber, note);
        y += roundf(ImGui::GetFontSize() * 1.5f);
    }
    // laid out once per release list (its generation: a body edited on GitHub comes with a new list), count, width,
    // look and language; each frame only paints what is in view
    struct Key {
        uint32_t list_gen;
        int count, game;
        float width, font;
        const char *lang;
        bool operator!=(const Key &o) const {
            return list_gen != o.list_gen || count != o.count || game != o.game || width != o.width || font != o.font ||
                   lang != o.lang;
        }
    };
    static NotesMd notes;
    static Key notes_key{};
    const Key key{st.list_gen, st.count, (int)game, roundf(width), ImGui::GetFontSize(), menu_lang()};
    if (key != notes_key) {
        NotesMdLook nl{font, ImGui::GetFontSize() * 0.86f, scale, text, game ? IM_COL32(255, 255, 255, 255) : text,
                       game ? look::kLabel : IM_COL32(89, 219, 245, 255), game};
        std::string md = notes_of(st);
        notes_md_layout(notes, md.c_str(), width, nl);
        notes_key = key;
    }
    notes_md_paint(dl, notes, ImVec2(p.x, p.y + y), clip0, clip1);
    y += notes.height;
    ImGui::Dummy(ImVec2(width, y));
    ImGui::EndChild();
    if (game) ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

// A full-screen catcher under a window over F1: it dims F1 and takes every click and wheel turn outside the window, so
// nothing behind it (tabs, rows, Continue) reacts while the window is up. It is brought to the front without taking
// the focus: the window below takes it every frame, and two windows taking turns would cancel each D-pad move.
static void catch_outside(uint32_t w, uint32_t h) {
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2((float)w, (float)h), ImGuiCond_Always);
    ImGui::Begin("##update_catch", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                                ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground |
                                                ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(0, 0), ImVec2((float)w, (float)h), IM_COL32(0, 0, 0, 110));
    ImGui::SetCursorScreenPos(ImVec2(0, 0));
    if (ImGui::InvisibleButton("##catch", ImVec2((float)w, (float)h))) rt_log("update: a click outside the window was caught");
    ImGui::End();
}

static void status_window(const char *version, uint32_t w, uint32_t h, float scale, bool pad);

// The item just drawn takes the cursor (a window's first frame): pad shows the nav cursor.
static void take_cursor(bool pad) {
    ImGui::SetItemDefaultFocus();
    ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
    ImGui::GetCurrentContext()->NavCursorVisible = pad;
}

void upd_ui_window(const char *version, uint32_t w, uint32_t h, float scale, bool pad) {
    if (g_status) status_window(version, w, h, scale, pad);
    if (!g_window) return;
    UpdStatus st;
    const UpdRelease *r = newest(st);
    if (!r) {   // skipped elsewhere, the setting turned off, or the launcher: nothing to show
        g_window = false;
        return;
    }
    const bool game = look::on();
    catch_outside(w, h);
    const float ww = fminf(w * 0.80f, 1240 * scale), wh = fminf(h * 0.74f, 700 * scale);
    ImGui::SetNextWindowPos(ImVec2(w * 0.5f, h * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(ww, wh), ImGuiCond_Always);
    ImGui::SetNextWindowFocus();   // the window has the input while it is up (as the Quit prompt has)
    ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);   // Classic: the style's body, made opaque
    ImGui::PushStyleColor(ImGuiCol_WindowBg, game ? ImVec4(0, 0, 0, 0) : ImVec4(bg.x, bg.y, bg.z, 1));
    ImGui::Begin("##update", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                          ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleColor();
    const ImGuiStyle &gs = ImGui::GetStyle();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 a = ImGui::GetWindowPos(), b(a.x + ww, a.y + wh);
    char title[96], next[96];
    snprintf(title, sizeof title, menu_text(UI_UPD_TITLE), r->version);
    uint64_t size = asset_size(r);
    if (size) snprintf(next, sizeof next, menu_text(UI_UPD_SIZE_MB), r->version, size / 1048576.0);
    else snprintf(next, sizeof next, "%s", r->version);
    const ImU32 accent = st.critical ? kAmber : kMint;

    float top;
    if (game) {   // the body with cut corners, the slanted title tab, the cyan rule (as the F1 window, menu_frame)
        // opaque, as the style guide's confirm modals: the F1 rows behind never show through
        look::plate(dl, a, b, roundf(18 * scale), (look::kBody & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 255));
        float th = roundf(40 * scale), slant = roundf(26 * scale);
        ImVec2 ts = ImGui::CalcTextSize(title);
        look::title_tab(dl, a, ImVec2(a.x + roundf(26 * scale) + ts.x + roundf(46 * scale), a.y + th), slant, look::kTitleTab);
        dl->AddText(ImVec2(a.x + roundf(26 * scale), roundf(a.y + (th - ts.y) * 0.5f)), look::kText, title);
        dl->AddLine(ImVec2(a.x, a.y + th - 0.5f), ImVec2(b.x, a.y + th - 0.5f), look::kRule, 1.0f);
        top = th + roundf(24 * scale);
    } else {
        ImGui::TextColored(ImVec4(0.35f, 0.86f, 0.96f, 1), "%s", title);
        ImGui::Separator();
        top = ImGui::GetCursorPosY() + gs.ItemSpacing.y;
    }
    const float pad_x = roundf(28 * scale), foot = ImGui::GetFrameHeight() + roundf(24 * scale);
    const float left_w = roundf((ww - pad_x * 3) * 0.38f), right_x = pad_x * 2 + left_w;
    const float row_h = ImGui::GetFrameHeight() + roundf(6 * scale), row_gap = roundf(8 * scale);

    // left: the two version rows, then the choices
    ImGui::SetCursorPos(ImVec2(pad_x, top));
    auto info_row = [&](UiTextId label, const char *value, ImU32 col) {
        ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + left_w, p.y + row_h);
        if (game) look::plate(dl, p, q, roundf(10 * scale), look::kPlate);
        else dl->AddRectFilled(p, q, ImGui::GetColorU32(ImGuiCol_FrameBg), gs.FrameRounding);
        float ty = roundf(p.y + (row_h - ImGui::GetFontSize()) * 0.5f), m = roundf(16 * scale);
        const char *name = menu_text(label);
        dl->AddText(ImVec2(p.x + m, ty), game ? look::kText : ImGui::GetColorU32(ImGuiCol_Text), name);
        // a value wider than the room beside the label (the full version text) is drawn smaller, down to 75 %
        float fs = ImGui::GetFontSize(), vw = ImGui::CalcTextSize(value).x;
        float room = left_w - m * 3 - ImGui::CalcTextSize(name).x;
        if (vw > room && room > 0) fs = fmaxf(fs * room / vw, fs * 0.75f), vw = vw * fs / ImGui::GetFontSize();
        dl->AddText(ImGui::GetFont(), fs, ImVec2(q.x - m - vw, roundf(p.y + (row_h - fs) * 0.5f)), col, value);
        ImGui::Dummy(ImVec2(left_w, row_h));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap - gs.ItemSpacing.y);
        ImGui::SetCursorPosX(pad_x);
    };
    // the full version text (menu.cpp menu_version), with the build hash and the game version support asks for: the
    // title strip's plate shows only the short version while a release is out
    info_row(UI_UPD_YOU_HAVE, version, game ? look::kText : ImGui::GetColorU32(ImGuiCol_Text));
    info_row(UI_UPD_NEW, next, accent);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + roundf(8 * scale));
    ImGui::SetCursorPosX(pad_x);
    // Piece 1 offers these two; Download and prepare and Update when I quit come with the download (piece 2).
    bool skip_it = game ? look::button(menu_text(UI_UPD_SKIP), ImVec2(left_w, row_h), scale)
                        : ImGui::Button(menu_text(UI_UPD_SKIP), ImVec2(left_w, row_h));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap - gs.ItemSpacing.y);
    ImGui::SetCursorPosX(pad_x);
    bool page = game ? look::button(menu_text(UI_UPD_RELEASE_PAGE), ImVec2(left_w, row_h), scale)
                     : ImGui::Button(menu_text(UI_UPD_RELEASE_PAGE), ImVec2(left_w, row_h));
    if (g_window_new) {   // Release page takes the cursor: a quick Y then A must not skip (Skip can't be undone here)
        take_cursor(pad);
        g_window_new = false;
    }
    bool close = false;
    if (!game) {   // Classic has no hint line: a Close button under the choices
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap - gs.ItemSpacing.y);
        ImGui::SetCursorPosX(pad_x);
        close = ImGui::Button(menu_text(UI_UPD_HINT_CLOSE), ImVec2(left_w, row_h));
    }

    // right: the notes
    ImGui::SetCursorPos(ImVec2(right_x, top));
    notes_panel(st, ImVec2(ww - right_x - pad_x, wh - top - foot - roundf(8 * scale)), scale, game);

    if (game) {   // the footer's hints, right-aligned as in the mock-ups: A Select, L / R Scroll, B Close
        const char *k_a = pad ? "A" : "Enter", *k_l = pad ? "L" : "PgUp", *k_r = pad ? "R" : "PgDn", *k_b = pad ? "B" : "Esc";
        float hw = 0, g6 = roundf(6 * scale), g22 = roundf(22 * scale);
        hw += look::cap_width(k_a, scale, pad) + g6 + ImGui::CalcTextSize(menu_text(UI_UPD_HINT_SELECT)).x + g22;
        hw += look::cap_width(k_l, scale, false) + g6 + look::cap_width(k_r, scale, false) + g6 +
              ImGui::CalcTextSize(menu_text(UI_UPD_HINT_SCROLL)).x + g22;
        hw += look::cap_width(k_b, scale, pad) + g6 + ImGui::CalcTextSize(menu_text(UI_UPD_HINT_CLOSE)).x;
        float x = b.x - pad_x - hw, cy = b.y - foot * 0.5f - roundf(4 * scale);
        hint(dl, x, cy, k_a, pad, UI_UPD_HINT_SELECT, scale);
        x += look::cap(dl, x, cy, k_l, scale, false) + g6;
        hint(dl, x, cy, k_r, false, UI_UPD_HINT_SCROLL, scale);
        hint(dl, x, cy, k_b, pad, UI_UPD_HINT_CLOSE, scale);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) close = true;
    ImGui::End();
    if (skip_it) skip(r);
    else if (page) release_page(r);
    if (close) {
        rt_log("update: window closed");
        g_window = false;
    }
}

// ---- the status window: what the check knows when nothing newer is out

// "just now", "5 min ago", "3 h ago", "yesterday", "4 days ago" for a unix time (the check's clock).
static void ago(char *out, size_t n, int64_t t) {
    int64_t d = upd_now() - t;
    if (d < 60) snprintf(out, n, "%s", menu_text(UI_UPD_AGO_NOW));
    else if (d < 3600) snprintf(out, n, menu_text(UI_UPD_AGO_MIN), (int)(d / 60));
    else if (d < 86400) snprintf(out, n, menu_text(UI_UPD_AGO_HOURS), (int)(d / 3600));
    else if (d < 2 * 86400) snprintf(out, n, "%s", menu_text(UI_UPD_AGO_DAY));
    else snprintf(out, n, menu_text(UI_UPD_AGO_DAYS), (int)(d / 86400));
}

// The window's lines: a headline in its color, the reason under it, and a dim third line (the last good check).
struct StatusText {
    char head[192], why[256], last[160];
    ImU32 col;
};

static StatusText status_text(const UpdStatus &st) {
    StatusText t{};
    t.col = look::kText;
    char when[64];
    if (st.state == UPD_OFF) {
        snprintf(t.head, sizeof t.head, "%s", menu_text(UI_UPD_ST_OFF));
        snprintf(t.why, sizeof t.why, menu_text(UI_UPD_ST_OFF_HINT), menu_text(UI_MENU_TAB_GAME), menu_text(UI_UPD_CHECK));
        t.col = kDim;
    } else if (st.checking) {
        snprintf(t.head, sizeof t.head, "%s", menu_text(UI_UPD_ST_CHECKING));
    } else if (st.failed) {
        ago(when, sizeof when, st.attempt_at);
        snprintf(t.head, sizeof t.head, menu_text(UI_UPD_ST_FAILED), when);
        UiTextId why = st.fail == UPD_FAIL_RATE_LIMIT ? UI_UPD_WHY_RATE
                     : st.fail == UPD_FAIL_GITHUB     ? UI_UPD_WHY_GITHUB
                     : st.fail == UPD_FAIL_BAD_LIST   ? UI_UPD_WHY_LIST
                     : st.fail == UPD_FAIL_LOCAL      ? UI_UPD_WHY_LOCAL
                                                      : UI_UPD_WHY_OFFLINE;
        snprintf(t.why, sizeof t.why, "%s", menu_text(why));
        t.col = kAmber;
        if (st.checked_at > 0) {
            ago(when, sizeof when, st.checked_at);
            snprintf(t.last, sizeof t.last, menu_text(UI_UPD_ST_LAST_GOOD), when);
        }
    } else if (st.state == UPD_CURRENT) {
        ago(when, sizeof when, st.checked_at);
        snprintf(t.head, sizeof t.head, menu_text(UI_UPD_ST_CURRENT), when);
        t.col = kMint;
        // a newer release the player skipped, named here (the menu has no undo for a skip; after a failed check the
        // last good check takes this line)
        if (st.skipped[0]) snprintf(t.last, sizeof t.last, menu_text(UI_UPD_ST_SKIPPED), st.skipped);
    } else {   // UPD_IDLE: no check yet (it runs at the title screen)
        snprintf(t.head, sizeof t.head, "%s", menu_text(UI_UPD_ST_NEVER));
    }
    return t;
}

// The window in the update window's look, smaller: the title tab "Updates", the "You have" row, the status lines, and
// Check now (greyed while a check runs, while the check is off, for a minute after the last one, the button counting the
// seconds down, and for the hour after GitHub's rate limit). When a check finds a newer release, the update window takes its place.
static void status_window(const char *version, uint32_t w, uint32_t h, float scale, bool pad) {
    const UpdStatus &st = frame_status();
    if (st.state == UPD_LAUNCHER) { g_status = false; return; }
    UpdStatus now_st;
    if (newest(now_st)) {   // a check found one: show it (open_window closes this window)
        open_window("a check found a newer release");
        return;
    }
    const bool game = look::on();
    catch_outside(w, h);
    const StatusText t = status_text(st);
    const ImGuiStyle &gs = ImGui::GetStyle();
    const float pad_x = roundf(28 * scale), row_h = ImGui::GetFrameHeight() + roundf(6 * scale), row_gap = roundf(8 * scale);
    const float line = ImGui::GetFontSize() * 1.45f;
    const float th = game ? roundf(40 * scale) : ImGui::GetFrameHeightWithSpacing() + gs.ItemSpacing.y;
    const float ww = fminf(w * 0.80f, 720 * scale), inner = ww - pad_x * 2;
    // the reason wraps inside the window
    const ImVec2 why_sz = t.why[0] ? ImGui::CalcTextSize(t.why, nullptr, false, inner) : ImVec2(0, 0);
    const float foot = game ? ImGui::GetFrameHeight() + roundf(24 * scale) : roundf(24 * scale) + gs.WindowPadding.y;
    float body = row_h + roundf(20 * scale) + line + (t.why[0] ? why_sz.y + roundf(6 * scale) : 0) +
                 (t.last[0] ? line : 0) + roundf(20 * scale) + row_h + (game ? 0 : row_gap + row_h);
    const float wh = th + roundf(24 * scale) + body + foot;
    ImGui::SetNextWindowPos(ImVec2(w * 0.5f, h * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(ww, wh), ImGuiCond_Always);
    ImGui::SetNextWindowFocus();
    ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, game ? ImVec4(0, 0, 0, 0) : ImVec4(bg.x, bg.y, bg.z, 1));
    ImGui::Begin("##update_status", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleColor();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 a = ImGui::GetWindowPos(), b(a.x + ww, a.y + wh);
    const char *title = menu_text(UI_UPD_ST_TITLE);
    float top;
    if (game) {   // as the update window: opaque body with cut corners, the slanted title tab, the cyan rule
        look::plate(dl, a, b, roundf(18 * scale), (look::kBody & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 255));
        float slant = roundf(26 * scale);
        ImVec2 ts = ImGui::CalcTextSize(title);
        look::title_tab(dl, a, ImVec2(a.x + roundf(26 * scale) + ts.x + roundf(46 * scale), a.y + th), slant, look::kTitleTab);
        dl->AddText(ImVec2(a.x + roundf(26 * scale), roundf(a.y + (th - ts.y) * 0.5f)), look::kText, title);
        dl->AddLine(ImVec2(a.x, a.y + th - 0.5f), ImVec2(b.x, a.y + th - 0.5f), look::kRule, 1.0f);
        top = th + roundf(24 * scale);
    } else {
        ImGui::TextColored(ImVec4(0.35f, 0.86f, 0.96f, 1), "%s", title);
        ImGui::Separator();
        top = ImGui::GetCursorPosY() + gs.ItemSpacing.y;
    }
    const ImU32 text = game ? look::kText : ImGui::GetColorU32(ImGuiCol_Text);
    // the "You have" row: the full version text, as in the update window
    ImGui::SetCursorPos(ImVec2(pad_x, top));
    {
        ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + inner, p.y + row_h);
        if (game) look::plate(dl, p, q, roundf(10 * scale), look::kPlate);
        else dl->AddRectFilled(p, q, ImGui::GetColorU32(ImGuiCol_FrameBg), gs.FrameRounding);
        float ty = roundf(p.y + (row_h - ImGui::GetFontSize()) * 0.5f), m = roundf(16 * scale);
        const char *name = menu_text(UI_UPD_YOU_HAVE);
        dl->AddText(ImVec2(p.x + m, ty), text, name);
        float fs = ImGui::GetFontSize(), vw = ImGui::CalcTextSize(version).x;
        float room = inner - m * 3 - ImGui::CalcTextSize(name).x;
        if (vw > room && room > 0) fs = fmaxf(fs * room / vw, fs * 0.75f), vw = vw * fs / ImGui::GetFontSize();
        dl->AddText(ImGui::GetFont(), fs, ImVec2(q.x - m - vw, roundf(p.y + (row_h - fs) * 0.5f)), text, version);
        ImGui::Dummy(ImVec2(inner, row_h));
    }
    // the status: a headline with a dot in its color, the reason, the last good check
    float y = ImGui::GetCursorScreenPos().y + roundf(20 * scale) - gs.ItemSpacing.y;
    const float x = a.x + pad_x, dot = roundf(ImGui::GetFontSize() * 0.2f);
    const ImU32 head_col = game ? t.col : (t.col == look::kText ? text : t.col);
    dl->AddCircleFilled(ImVec2(x + dot, y + ImGui::GetFontSize() * 0.5f), dot, head_col, 16);
    const float hx = x + dot * 2 + roundf(10 * scale);
    dl->AddText(ImVec2(hx, y), head_col, t.head);
    dl->AddText(ImVec2(hx + fmaxf(roundf(0.5f * scale), 1.0f), y), head_col, t.head);   // semibold
    y += line;
    if (t.why[0]) {
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(x, y), text, t.why, nullptr, inner);
        y += why_sz.y + roundf(6 * scale);
    }
    if (t.last[0]) {
        dl->AddText(ImVec2(x, y), kDim, t.last);
        y += line;
    }
    y += roundf(20 * scale);
    // Check now: one a minute (update_check.c upd_check_now), never while off or while a check runs
    // the snapshot's time, no lock: the button counts the minute down; the hour after GitHub's limit shows no count
    // (the reason line says it)
    const int64_t left = st.check_now_at - upd_now();
    const int wait = left > 0 ? (int)left : 0;
    const bool idle = st.state != UPD_OFF && !st.checking;
    const bool can = idle && wait == 0;
    char shown[96], label[112];
    if (idle && wait > 0 && wait <= UPD_CHECK_NOW_GAP) snprintf(shown, sizeof shown, menu_text(UI_UPD_CHECK_NOW_WAIT), wait);
    else snprintf(shown, sizeof shown, "%s", menu_text(UI_UPD_CHECK_NOW));
    snprintf(label, sizeof label, "%s###check_now", shown);
    const float bw = fminf(inner, fmaxf(roundf(300 * scale), ImGui::CalcTextSize(label, nullptr, true).x + roundf(60 * scale)));
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    bool check = false;
    if (game) {
        if (can) {
            check = look::button(label, ImVec2(bw, row_h), scale);
        } else {   // greyed: a dim plate and dim text, out of the D-pad's way
            ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + bw, p.y + row_h);
            look::plate(dl, p, q, roundf(10 * scale), (look::kPlate & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 80));
            const char *end = ImGui::FindRenderedTextEnd(label);
            ImVec2 ts = ImGui::CalcTextSize(label, end);
            dl->AddText(ImVec2(roundf(p.x + (bw - ts.x) * 0.5f), roundf(p.y + (row_h - ts.y) * 0.5f)), kDim, label, end);
            ImGui::Dummy(ImVec2(bw, row_h));
        }
    } else {
        ImGui::BeginDisabled(!can);
        check = ImGui::Button(label, ImVec2(bw, row_h));
        ImGui::EndDisabled();
    }
    if (g_status_new && can) take_cursor(pad);   // Check now takes the cursor when it can be pressed
    bool close = false;
    if (!game) {   // Classic has no hint line: a Close button under Check now
        ImGui::SetCursorScreenPos(ImVec2(x, y + row_h + row_gap));
        close = ImGui::Button(menu_text(UI_UPD_HINT_CLOSE), ImVec2(bw, row_h));
        if (g_status_new && !can) take_cursor(pad);
    }
    g_status_new = false;
    if (game) {   // the footer's hints: A Select (while Check now can be pressed), B Close
        const char *k_a = pad ? "A" : "Enter", *k_b = pad ? "B" : "Esc";
        float g6 = roundf(6 * scale), g22 = roundf(22 * scale), hw = 0;
        if (can) hw += look::cap_width(k_a, scale, pad) + g6 + ImGui::CalcTextSize(menu_text(UI_UPD_HINT_SELECT)).x + g22;
        hw += look::cap_width(k_b, scale, pad) + g6 + ImGui::CalcTextSize(menu_text(UI_UPD_HINT_CLOSE)).x;
        float hx2 = b.x - pad_x - hw, cy = b.y - foot * 0.5f - roundf(4 * scale);
        if (can) hint(dl, hx2, cy, k_a, pad, UI_UPD_HINT_SELECT, scale);
        hint(dl, hx2, cy, k_b, pad, UI_UPD_HINT_CLOSE, scale);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) close = true;
    ImGui::End();
    if (check) upd_check_now();
    if (close) {
        rt_log("update: status window closed");
        g_status = false;
    }
}
