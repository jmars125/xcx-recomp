// In-game updates, the screens: ui/update_ui.h says what each piece is. The data comes from runtime/update_check.c as
// snapshots (upd_status); the notes are drawn by ui/notes_md.cpp.
#include "ui/update_ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <string>

#include "imgui_internal.h"   // NavCursorVisible
#include "ui/menu.h"
#include "ui/menu_look.h"
#include "ui/notes_md.h"

extern "C" {
#include "platform/platform.h"
#include "romfs_mods.h"
#include "ui_text.h"
#include "update_check.h"
#include "update_get.h"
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
bool g_card_ready;           // the card says the background build is done (not that a release is out)
bool g_card_name_checked;   // the release title's glyphs were looked for in the font (it is dropped when any is missing)
// The last in-game update that did not finish (update/result.json), read once per opening of the window
bool g_last_read, g_last_failed;
char g_last_v[32], g_last_err[64];
int g_last_exit;
// The cursor after the download's state changes: Cancel while it runs, else Release page again (never Restart: a
// stray A must not restart the game). -1: nothing to move.
int g_upg_busy_seen = -1;
// Restart and update was pressed once in the world: the next press restarts (anything since the last save is lost, as
// F1's Restart says); any other choice, or the window closing, takes it back. At the title screen one press restarts.
bool g_restart_armed;
bool g_rollback_armed;       // Go back, the same way: a second press in the world
enum { FOCUS_NONE, FOCUS_CANCEL, FOCUS_PAGE } g_focus;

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
    g_window = g_window_new = g_notes_top = true;
    g_last_read = false;
    g_upg_busy_seen = -1;
    g_restart_armed = g_rollback_armed = false;
    rt_log("update: window opened (%s)", why);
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
            // the update folder is looked at once per run (a package ready from an earlier run, and the one an
            // update just installed, which goes on a thread of its own; update_get.c)
            upg_scan();
        } else {       // into the world: no update card there (only the build's own ready card, below, when the player
                       // kept the build going in the world)
            g_title_at_ms = 0, g_card_at_ms = 0, g_card_done = true;
        }
    }
    // the background build: by itself at the title screen, in the world only when the player asked (update_get.c)
    upg_stage_tick(title == 1);
    char built[32];
    if (upg_stage_take_done(built, sizeof built) && !menu_open) {   // done: a card says so (F1 open: the window does)
        snprintf(g_card_version, sizeof g_card_version, "%s", built);
        g_card_name[0] = 0;
        g_card_critical = false;
        g_card_ready = g_card_name_checked = true;
        g_card_at_ms = now;
        g_card_drawn_ms = 0, g_card_frames = 0;
        rt_log("update: card: %s is built", built);
    }
    if (menu_open && !g_menu_was_open && g_card_at_ms) {   // F1 while the card is up: it shows what's new
        g_card_at_ms = 0;
        open_window("from the title card");
    }
    if (!menu_open && g_menu_was_open) g_window = false;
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
        g_card_ready = g_card_name_checked = false;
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
    snprintf(title, sizeof title, ui_text(g_card_ready ? UI_UPD_CARD_READY : UI_UPD_CARD_TITLE), g_card_version);
    const char *line2 = g_card_ready ? ui_text(UI_UPD_CARD_READY_LINE) : g_card_critical ? ui_text(UI_UPD_CARD_IMPORTANT) : g_card_name;
    const char *press = ui_text(g_card_ready ? UI_UPD_CARD_READY_PRESS : UI_UPD_CARD_PRESS), *mark = strstr(press, "%s");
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

// The last update kept the version it replaced, and nothing newer is out: the plate and the window offer going back.
static bool kept_only(char *kept, size_t n) {
    UpdStatus st;
    // nor with the check off: whether something newer is out is not known then, and off means no plate
    if (newest(st) || st.state == UPD_LAUNCHER || st.state == UPD_OFF) return false;
    return upg_rollback_offered(kept, n);
}

void upd_ui_keys(bool typing) {
    if (g_window) return;
    if (!ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false) && (typing || !ImGui::IsKeyPressed(ImGuiKey_U, false))) return;
    UpdStatus st;
    char kept[32];
    if (newest(st) || kept_only(kept, sizeof kept)) open_window(ImGui::IsKeyPressed(ImGuiKey_U, false) ? "U" : "Y");
}

// The plate's texts: the installed version, then what is new; false for no plate. Under RecompLauncher the full
// version text (menu.cpp menu_version: the build hash and the game version support asks for), then RecompLauncher.
static bool plate_texts(const char *version, char *have, size_t hn, char *what, size_t wn, bool *live, bool *critical) {
    UpdStatus st;
    const UpdRelease *r = newest(st);
    *live = *critical = false;
    if (st.state == UPD_LAUNCHER) {
        snprintf(have, hn, "%s", version);
        snprintf(what, wn, "%s", menu_text(UI_UPD_LAUNCHER));
        return true;
    }
    char kept[32];
    if (!r && kept_only(kept, sizeof kept)) {   // "0.2.1 · 0.2.0 kept": the window offers going back
        upd_installed(have, hn);
        snprintf(what, wn, menu_text(UI_UPD_PLATE_KEPT), kept);
        *live = true;
        return true;
    }
    if (!r) return false;
    upd_installed(have, hn);
    *critical = st.critical != nullptr;
    snprintf(what, wn, menu_text(*critical ? UI_UPD_PLATE_IMPORTANT : UI_UPD_PLATE_AVAILABLE), r->version);
    *live = true;
    return true;
}

bool upd_ui_plate_game(const char *version, float right, float cy, float fs, float scale, bool pad) {
    char have[128], what[128];
    bool live, critical;
    if (!plate_texts(version, have, sizeof have, what, sizeof what, &live, &critical)) return false;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *font = ImGui::GetFont();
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
    return true;
}

bool upd_ui_plate_classic(const char *version, bool pad) {
    char have[128], what[128];
    bool live, critical;
    if (!plate_texts(version, have, sizeof have, what, sizeof what, &live, &critical)) return false;
    char left[160], right[160];
    snprintf(left, sizeof left, "%s \xC2\xB7 ", have);
    snprintf(right, sizeof right, live ? "%s  (%s)" : "%s", what, pad ? "Y" : "U");
    const float w = ImGui::CalcTextSize(left).x + ImGui::CalcTextSize(right).x;
    ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - w);
    ImGui::TextDisabled("%s", left);
    ImGui::SameLine(0, 0);
    if (!live) {
        ImGui::TextDisabled("%s", right);
        return true;
    }
    ImGui::TextColored(critical ? ImVec4(0.94f, 0.70f, 0.27f, 1) : ImVec4(0.38f, 0.84f, 0.59f, 1), "%s", right);
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) open_window("click");
    }
    return true;
}

// ---- the update window

bool upd_ui_window_up(void) { return g_window; }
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

void upd_ui_window(const char *version, uint32_t w, uint32_t h, float scale, bool pad) {
    if (!g_window) return;
    UpdStatus st;
    const UpdRelease *r = newest(st);
    // nothing newer, but the last update kept the version it replaced: the window offers going back to it
    char kept[32] = "";
    const bool back_only = !r && kept_only(kept, sizeof kept);
    if (!r && !back_only) {   // skipped elsewhere, the setting turned off, or the launcher: nothing to show
        g_window = false;
        return;
    }
    char have[32];
    upd_installed(have, sizeof have);
    const bool game = look::on();
    // a full-screen catcher under the window: it dims F1 and takes every click and wheel turn outside the window, so
    // nothing behind it (tabs, rows, Continue) reacts while the window is up. It is brought to the front without taking
    // the focus: the window below takes it every frame, and two windows taking turns would cancel each D-pad move.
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
    if (r) {
        snprintf(title, sizeof title, menu_text(UI_UPD_TITLE), r->version);
        uint64_t size = asset_size(r);
        if (size) snprintf(next, sizeof next, menu_text(UI_UPD_SIZE_MB), r->version, size / 1048576.0);
        else snprintf(next, sizeof next, "%s", r->version);
    } else {
        snprintf(title, sizeof title, menu_text(UI_UPD_TITLE_KEPT), have);
        snprintf(next, sizeof next, "%s", kept);
    }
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
    if (r) info_row(UI_UPD_NEW, next, accent);
    else info_row(UI_UPD_KEPT, next, game ? look::kText : ImGui::GetColorU32(ImGuiCol_Text));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + roundf(8 * scale));
    ImGui::SetCursorPosX(pad_x);
    // the download and the switch (update_get.c): offered when the release has this system's Setup package with a digest
    auto take_focus = [&]() {
        ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
        ImGui::GetCurrentContext()->NavCursorVisible = pad;
        g_focus = FOCUS_NONE;
    };
    auto button = [&](UiTextId label) {
        bool hit = game ? look::button(menu_text(label), ImVec2(left_w, row_h), scale)
                        : ImGui::Button(menu_text(label), ImVec2(left_w, row_h));
        if (label == UI_UPD_CANCEL && g_focus == FOCUS_CANCEL) take_focus();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap - gs.ItemSpacing.y);
        ImGui::SetCursorPosX(pad_x);
        return hit;
    };
    auto line = [&](const char *t, ImU32 col) {   // a wrapped line in the left column, a little smaller than the rows
        ImGui::SetCursorPosX(pad_x);
        ImGui::PushTextWrapPos(pad_x + left_w);
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        ImGui::SetWindowFontScale(0.86f);
        ImGui::TextUnformatted(t);
        ImGui::SetWindowFontScale(1.0f);
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap);
        ImGui::SetCursorPosX(pad_x);
    };
    const ImU32 plain = game ? look::kText : ImGui::GetColorU32(ImGuiCol_Text), dim = kDim;
    bool get = false, cancel = false, restart = false, drop = false, keep = false, pause = false, back = false;
    // a row's plate filled to frac, with msg on it: the download's and the background build's bar
    auto bar = [&](const char *msg, float frac) {
        ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + left_w, p.y + row_h);
        if (game) look::plate(dl, p, q, roundf(10 * scale), look::kPlate);
        else dl->AddRectFilled(p, q, ImGui::GetColorU32(ImGuiCol_FrameBg), gs.FrameRounding);
        if (frac > 0) dl->AddRectFilled(p, ImVec2(p.x + (q.x - p.x) * fminf(frac, 1.0f), q.y), (accent & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 90));
        ImVec2 ts = ImGui::CalcTextSize(msg);
        dl->AddText(ImVec2(roundf(p.x + (left_w - ts.x) * 0.5f), roundf(p.y + (row_h - ts.y) * 0.5f)), plain, msg);
        ImGui::Dummy(ImVec2(left_w, row_h));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap - gs.ItemSpacing.y);
        ImGui::SetCursorPosX(pad_x);
    };
    if (r && upg_offered(r)) {
        const UpgStatus u = upg_status();
        const bool busy = u.state == UPG_DOWNLOADING || u.state == UPG_VERIFYING || u.state == UPG_UNPACKING;
        if (g_upg_busy_seen >= 0 && (int)busy != g_upg_busy_seen) g_focus = busy ? FOCUS_CANCEL : FOCUS_PAGE;
        g_upg_busy_seen = busy;
        // ready for this release's own file only: a package ready for an older release, or for a file this release
        // no longer lists (published again), is offered as Update, which replaces it
        const UpdAsset *want = upg_asset(r);
        const bool ready = u.state == UPG_READY && !strcmp(u.version, r->version) &&
                           (!u.sha256[0] || !want || !strcmp(u.sha256, want->sha256));
        char msg[320];
        if (busy) {
            float frac = u.total ? (float)((double)u.done / (double)u.total) : 0.0f;
            if (u.state == UPG_DOWNLOADING) snprintf(msg, sizeof msg, menu_text(UI_UPD_DOWNLOADING), u.done / 1048576.0, u.total / 1048576.0);
            else snprintf(msg, sizeof msg, "%s", menu_text(u.state == UPG_VERIFYING ? UI_UPD_VERIFYING : UI_UPD_UNPACKING));
            bar(msg, frac);
            cancel = button(UI_UPD_CANCEL);
        } else if (ready) {
            // the background build (update_get.c upg_stage_tick): at the title by itself, in the world on a press
            const bool world = g_title_seen != 1;
            switch (u.stage) {
            case UPG_STAGE_BUILDING:
                snprintf(msg, sizeof msg, menu_text(UI_UPD_BUILDING), r->version, u.stage_frac * 100.0);
                bar(msg, u.stage_frac);
                if (world && u.stage_kept) {
                    pause = button(UI_UPD_BUILD_PAUSE);
                    line(menu_text(UI_UPD_BUILD_KEEP_NOTE), dim);
                } else {
                    line(menu_text(UI_UPD_BUILD_PAUSES), dim);
                }
                break;
            case UPG_STAGE_WAITING:
                snprintf(msg, sizeof msg, menu_text(UI_UPD_BUILD_WAITING), r->version, u.stage_frac * 100.0);
                line(msg, dim);
                if (world) {
                    keep = button(UI_UPD_BUILD_KEEP);
                    line(menu_text(UI_UPD_BUILD_KEEP_NOTE), dim);
                }
                break;
            case UPG_STAGE_STAGED:
                snprintf(msg, sizeof msg, menu_text(UI_UPD_STAGED), r->version);
                line(msg, kMint);
                break;
            case UPG_STAGE_FAILED:   // Setup's exit 3: the long way needs the game files too, so it says that
                snprintf(msg, sizeof msg, menu_text(u.stage_exit == 3 ? UI_UPD_LAST_NEEDS_FILES : UI_UPD_BUILD_FAILED),
                         r->version);
                line(msg, kAmber);
                break;
            default:   // no background build (the check is off): it installs at quit by a rebuild in place
                snprintf(msg, sizeof msg, menu_text(UI_UPD_READY), r->version);
                line(msg, kMint);
            }
            restart = button(UI_UPD_RESTART);
            if (g_restart_armed) line(menu_text(UI_MODS_RESTART_CONFIRM), kAmber);
            drop = button(UI_UPD_DROP);
            line(menu_text(u.stage == UPG_STAGE_STAGED ? UI_UPD_SWAP_NOTE : UI_UPD_SAVES_NOTE), dim);
        } else {
            if (!g_last_read) {
                g_last_read = true;
                g_last_failed = upg_last_failure(g_last_v, sizeof g_last_v, g_last_err, sizeof g_last_err, &g_last_exit);
            }
            if (u.state == UPG_FAILED) {
                static const UiTextId ids[] = {UI_UPD_STOPPED, UI_UPD_STOPPED, UI_UPD_ERR_OFFLINE, UI_UPD_ERR_DOWNLOAD,
                                               UI_UPD_ERR_CHECKSUM, UI_UPD_ERR_DISK, UI_UPD_ERR_WRITE, UI_UPD_ERR_DAMAGED};
                UiTextId id = (unsigned)u.error < sizeof ids / sizeof *ids ? ids[u.error] : UI_UPD_ERR_DOWNLOAD;
                snprintf(msg, sizeof msg, menu_text(id), u.need / 1e9);
                line(msg, kAmber);
            } else if (u.error == UPG_ERR_CANCELLED) {
                line(menu_text(UI_UPD_STOPPED), dim);
            } else if (g_last_failed) {
                snprintf(msg, sizeof msg, menu_text(g_last_exit == 3 ? UI_UPD_LAST_NEEDS_FILES : UI_UPD_LAST_FAILED), g_last_v);
                line(msg, kAmber);
            }
            if (u.state == UPG_READY && strcmp(u.version, r->version)) {   // installs at quit unless Update replaces it
                snprintf(msg, sizeof msg, menu_text(UI_UPD_READY), u.version);
                line(msg, dim);
            }
            get = button(u.state == UPG_FAILED ? UI_UPD_GET_AGAIN : UI_UPD_GET);
        }
    }
    bool skip_it = false, page = false;
    if (back_only) {   // going back to the kept version: always a second press, as Restart in the world
        char label[96];
        snprintf(label, sizeof label, menu_text(UI_UPD_ROLLBACK), kept);
        back = game ? look::button(label, ImVec2(left_w, row_h), scale) : ImGui::Button(label, ImVec2(left_w, row_h));
        if (g_window_new) {   // the window's one choice takes the cursor (a single A only asks first)
            ImGui::SetItemDefaultFocus();
            ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
            ImGui::GetCurrentContext()->NavCursorVisible = pad;
            g_window_new = false;
        }
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap - gs.ItemSpacing.y);
        ImGui::SetCursorPosX(pad_x);
        if (g_rollback_armed) line(menu_text(UI_MODS_RESTART_CONFIRM), kAmber);
        char note[256];
        snprintf(note, sizeof note, menu_text(UI_UPD_ROLLBACK_NOTE), kept);
        line(note, dim);
    } else {
        skip_it = game ? look::button(menu_text(UI_UPD_SKIP), ImVec2(left_w, row_h), scale)
                       : ImGui::Button(menu_text(UI_UPD_SKIP), ImVec2(left_w, row_h));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap - gs.ItemSpacing.y);
        ImGui::SetCursorPosX(pad_x);
        page = game ? look::button(menu_text(UI_UPD_RELEASE_PAGE), ImVec2(left_w, row_h), scale)
                    : ImGui::Button(menu_text(UI_UPD_RELEASE_PAGE), ImVec2(left_w, row_h));
        if (g_focus == FOCUS_PAGE) take_focus();
    }
    if (g_window_new) {   // Release page takes the cursor: a quick Y then A must not skip (Skip can't be undone here)
        ImGui::SetItemDefaultFocus();
        ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
        ImGui::GetCurrentContext()->NavCursorVisible = pad;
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
    const ImVec2 notes_size(ww - right_x - pad_x, wh - top - foot - roundf(8 * scale));
    // NoNav on the window alone is not enough: ImGui's EndChild still adds a scrolling child to its parent as a nav
    // target, and UP from Skip then landed on the notes when a wrapped note made the gap to the button above larger
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    if (r) {
        notes_panel(st, notes_size, scale, game);
    } else {   // going back: what it does, in the notes' place
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(roundf(20 * scale), roundf(16 * scale)));
        if (game) ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.04f, 0.06f, 0.10f, 0.55f));
        ImGui::BeginChild("##kept", notes_size, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_NoNav);
        char about[512];
        snprintf(about, sizeof about, menu_text(UI_UPD_KEPT_ABOUT), have, kept);
        ImGui::PushStyleColor(ImGuiCol_Text, plain);
        ImGui::TextWrapped("%s", about);
        ImGui::PopStyleColor();
        ImGui::EndChild();
        if (game) ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }
    ImGui::PopItemFlag();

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
    if (!restart && (skip_it || page || get || cancel || drop || keep || pause || back || close)) g_restart_armed = false;
    if (!back && (skip_it || page || get || cancel || drop || keep || pause || restart || close)) g_rollback_armed = false;
    if (skip_it) skip(r);
    else if (page) release_page(r);
    else if (get) rt_log("update: Update pressed for %s%s", r->tag, upg_start(r) ? "" : ": not started");
    else if (cancel || drop) {
        upg_cancel();
        g_focus = FOCUS_PAGE;   // the button is gone: the cursor back on Release page
    }
    else if (keep || pause) {
        upg_stage_keep(keep);
        g_focus = FOCUS_PAGE;   // the button changes: the cursor back on Release page
    }
    else if (back && !g_rollback_armed) {
        g_rollback_armed = true;
        rt_log("update: Go back to %s asks first", kept);
    } else if (back) {
        g_rollback_armed = false;
        if (upg_rollback_now()) gfx_window_request_close();   // the helper starts as the game quits
    }
    else if (restart && g_title_seen != 1 && !g_restart_armed) {
        g_restart_armed = true;
        rt_log("update: Restart and update asks first (in the world)");
    } else if (restart) {
        g_restart_armed = false;
        if (upg_restart_now()) gfx_window_request_close();   // as F1's Restart: the helper starts as the game quits
    }
    if (close) {
        rt_log("update: window closed");
        g_window = false;
    }
}
