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
#include "cfg.h"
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
// What's new: the installed version's notes, once at the title screen after an update, or from the plate under
// RecompLauncher
bool g_wn;                   // the What's new window is up
bool g_wn_new;               // it opens this frame: the first Try it (else the Credits link) takes the cursor, the notes start at the top
bool g_wn_ours;              // the window opened F1 for itself: closing it closes F1 too
bool g_wn_want_menu;         // the title screen wants F1 open for the window (menu.cpp upd_ui_take_open)
bool g_wn_want_close;        // the window closed and F1 was opened for it (menu.cpp upd_ui_take_close)
char g_wn_try[64];           // Try it: the setting whose row F1 goes to (menu.cpp upd_ui_take_try)
bool g_wn_try_ok[UPD_WN_HIGHLIGHTS];   // the highlight's setting is one of this build's: it gets Try it (the release only
                                       // checks a key's shape; a key renamed or removed since gets a card without it)
char g_wn_text[UPD_WN_HIGHLIGHTS][640];   // each highlight's line as plain text (notes_md_plain), made when it opens
bool g_wn_armed;             // A, Enter and Space were all up for 0.4 s since it opened: a player tapping A through the
                             // title screen after an update never fires Try it or the Credits link by accident
double g_wn_up_since = -1;   // ImGui time those keys have been up since (-1: one is down)
bool g_wn_credits;           // the Credits link was chosen: F1 shows its Credits tab (menu.cpp upd_ui_take_credits)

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
    rt_log("update: window opened (%s)", why);
}

void open_whats_new(const char *why, bool ours) {
    if (g_wn || !upd_whats_new()) return;
    g_window = false;
    g_wn = g_wn_new = true;
    const UpdWhatsNew *wn = upd_whats_new();
    for (int i = 0; i < wn->highlight_count; i++) {
        g_wn_try_ok[i] = wn->highlight[i].setting[0] && cfg_known(wn->highlight[i].setting);
        notes_md_plain(wn->highlight[i].text, g_wn_text[i], sizeof g_wn_text[i]);
        if (wn->highlight[i].setting[0] && !g_wn_try_ok[i])
            rt_log("update: what's new: %s names no setting of this build (%s): no Try it", wn->highlight[i].title,
                   wn->highlight[i].setting);
    }
    g_wn_armed = false;
    g_wn_up_since = -1;
    g_wn_ours = ours;
    upd_whats_new_seen();   // shown once: the record is written now, whatever the player does next
    rt_log("update: what's new %s opened (%s)", upd_whats_new()->version, why);
}

void close_whats_new(const char *why) {
    if (!g_wn) return;
    g_wn = false;
    if (g_wn_ours) g_wn_want_close = true;
    g_wn_ours = false;
    rt_log("update: what's new closed (%s)", why);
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
            g_wn_want_menu = false;   // What's new waits for the next title screen
        }
    }
    if (menu_open && !g_menu_was_open && g_card_at_ms) {   // F1 while the card is up: it shows what's new
        g_card_at_ms = 0;
        open_window("from the title card");
    }
    if (!menu_open && g_menu_was_open) {
        g_window = false;
        if (g_wn) rt_log("update: what's new closed (menu closed)");
        g_wn = g_wn_ours = false;
        g_wn_try[0] = 0;          // a Try it chosen the frame F1 closed: dropped, never carried to the next open
    }
    if (menu_open && !g_menu_was_open && g_wn_want_menu) {   // F1 opened for What's new
        g_wn_want_menu = false;
        open_whats_new("title screen", true);
    }
    g_menu_was_open = menu_open;
    bool card_over = g_card_drawn_ms && now - g_card_drawn_ms > (uint64_t)(kCardSecs * 1000) && g_card_frames >= kCardFrames;
    if (g_card_at_ms && card_over) g_card_at_ms = 0;
    if (!title || g_card_done || menu_open || now < g_next_look_ms) return;
    g_next_look_ms = now + 500;
    // What's new comes first: the first start on a new version opens F1 with it (menu.cpp upd_ui_take_open); the card
    // waits until it has been seen
    if (upd_whats_new_due()) {
        if (!g_wn_want_menu) rt_log("update: what's new due at the title screen");
        g_wn_want_menu = true;
        return;
    }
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

// The plate's action: the update window while a release is out, else (RecompLauncher) the installed notes.
static void plate_open(const char *why) {
    UpdStatus st;
    if (newest(st)) open_window(why);
    else if (st.state == UPD_LAUNCHER) open_whats_new(why, false);
}

void upd_ui_keys(bool typing) {
    if (g_window || g_wn) return;
    if (!ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false) && (typing || !ImGui::IsKeyPressed(ImGuiKey_U, false))) return;
    plate_open(ImGui::IsKeyPressed(ImGuiKey_U, false) ? "U" : "Y");
}

// The plate's texts: the installed version, then what is new; false for no plate. Under RecompLauncher the full
// version text (menu.cpp menu_version: the build hash and the game version support asks for), then RecompLauncher.
// opens: the plate is a button with a key cap; live: a newer release (bright text, the dot). Under RecompLauncher the
// plate opens the installed version's notes (What's new) when the install has them: opens without live.
static bool plate_texts(const char *version, char *have, size_t hn, char *what, size_t wn, bool *live, bool *critical,
                        bool *opens) {
    UpdStatus st;
    const UpdRelease *r = newest(st);
    *live = *critical = *opens = false;
    if (st.state == UPD_LAUNCHER) {
        snprintf(have, hn, "%s", version);
        snprintf(what, wn, "%s", menu_text(UI_UPD_LAUNCHER));
        *opens = upd_whats_new() != nullptr;
        return true;
    }
    if (!r) return false;
    upd_installed(have, hn);
    *critical = st.critical != nullptr;
    snprintf(what, wn, menu_text(*critical ? UI_UPD_PLATE_IMPORTANT : UI_UPD_PLATE_AVAILABLE), r->version);
    *live = *opens = true;
    return true;
}

bool upd_ui_plate_game(const char *version, float right, float cy, float fs, float scale, bool pad) {
    char have[128], what[128];
    bool live, critical, opens;
    if (!plate_texts(version, have, sizeof have, what, sizeof what, &live, &critical, &opens)) return false;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *font = ImGui::GetFont();
    const char *sep = "  \xC2\xB7  ";
    const float hw = font->CalcTextSizeA(fs, FLT_MAX, 0, have).x, sw = font->CalcTextSizeA(fs, FLT_MAX, 0, sep).x;
    const float ww = font->CalcTextSizeA(fs, FLT_MAX, 0, what).x;
    const float dot = roundf(fs * 0.2f), gap = roundf(8 * scale), padx = roundf(10 * scale);
    const char *cap = pad ? "Y" : "U";
    const float capw = opens ? look::cap_width(cap, scale, pad) : 0;
    const float inner = hw + sw + ww + (live ? gap + dot * 2 : 0) + (opens ? gap + capw : 0);
    const float ph = fmaxf(roundf(fs * 1.55f), roundf(ImGui::GetFontSize() * 1.05f) + roundf(4 * scale));   // room for the cap
    const ImVec2 a(right - inner - padx * 2, roundf(cy - ph * 0.5f)), b(right, a.y + ph);
    bool hov = false;
    if (opens) {   // the whole plate is a click target (no nav item: Y is the pad's way)
        ImVec2 keep = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(a);
        if (ImGui::InvisibleButton("##update_plate", ImVec2(b.x - a.x, b.y - a.y))) plate_open("click");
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
        x += dot;
    }
    if (opens) look::cap(dl, x + gap, cy, cap, scale, pad);
    return true;
}

bool upd_ui_plate_classic(const char *version, bool pad) {
    char have[128], what[128];
    bool live, critical, opens;
    if (!plate_texts(version, have, sizeof have, what, sizeof what, &live, &critical, &opens)) return false;
    char left[160], right[160];
    snprintf(left, sizeof left, "%s \xC2\xB7 ", have);
    snprintf(right, sizeof right, opens ? "%s  (%s)" : "%s", what, pad ? "Y" : "U");
    const float w = ImGui::CalcTextSize(left).x + ImGui::CalcTextSize(right).x;
    ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - w);
    ImGui::TextDisabled("%s", left);
    ImGui::SameLine(0, 0);
    if (!opens) {
        ImGui::TextDisabled("%s", right);
        return true;
    }
    if (live) ImGui::TextColored(critical ? ImVec4(0.94f, 0.70f, 0.27f, 1) : ImVec4(0.38f, 0.84f, 0.59f, 1), "%s", right);
    else ImGui::TextDisabled("%s", right);
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) plate_open("click");
    }
    return true;
}

// ---- the update window

bool upd_ui_window_up(void) { return g_window || g_wn; }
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

// A full-screen catcher under a window (the update window, What's new): it dims F1 and takes every click and wheel turn
// outside the window, so nothing behind it (tabs, rows, Continue) reacts while the window is up. It is brought to the
// front without taking the focus: the window above takes it every frame, and two windows taking turns would cancel
// each D-pad move.
static void catcher(uint32_t w, uint32_t h) {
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

void upd_ui_window(const char *version, uint32_t w, uint32_t h, float scale, bool pad) {
    if (!g_window) return;
    UpdStatus st;
    const UpdRelease *r = newest(st);
    if (!r) {   // skipped elsewhere, the setting turned off, or the launcher: nothing to show
        g_window = false;
        return;
    }
    const bool game = look::on();
    catcher(w, h);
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

// ---- What's new: the installed version's notes, once after an update (the title screen opens F1 for it), or from the
// plate under RecompLauncher. Over F1 like the update window, in its frame: the highlights as cards (a card whose
// highlight adds a setting is a button: Try it opens F1 on that row), the release's contributors on a strip of their
// own under them, then every change by area in the notes pane. Menu text in the menu's language; the notes themselves
// are English (Setup writes them from the changelog).


bool upd_ui_take_open(void) {
    bool v = g_wn_want_menu && upd_whats_new_due();
    if (g_wn_want_menu && !v) g_wn_want_menu = false;   // turned off meanwhile
    return v;
}

bool upd_ui_take_close(void) {
    bool v = g_wn_want_close;
    g_wn_want_close = false;
    return v;
}

const char *upd_ui_take_try(void) {
    static char key[64];
    if (!g_wn_try[0]) return nullptr;
    snprintf(key, sizeof key, "%s", g_wn_try);
    g_wn_try[0] = 0;
    return key;
}

bool upd_ui_take_credits(void) {
    bool v = g_wn_credits;
    g_wn_credits = false;
    return v;
}

// The contributors' link: the window closes and F1 stays open on its Credits tab, where everyone who built the game is.
static void to_credits(void) {
    rt_log("update: what's new: credits");
    g_wn_credits = true;
    g_wn = false;
    g_wn_ours = false;
}

static void try_it(const UpdHighlight &h) {
    rt_log("update: what's new: try it %s", h.setting);
    snprintf(g_wn_try, sizeof g_wn_try, "%s", h.setting);
    g_wn = false;
    g_wn_ours = false;   // F1 stays open on the row
}

// "A · B · C": the contributors, joined, in at most three lines of width w at font size fs; names that don't fit end
// it as "+N" (everyone is on the Credits tab, which the strip links to), so a long list never pushes out the notes.
static std::string people_fit(const UpdWhatsNew &wn, ImFont *f, float fs, float w) {
    const char *sep = "  \xC2\xB7  ";
    const float most = f->CalcTextSizeA(fs, FLT_MAX, 0, "A").y * 3.5f;
    std::string s;
    for (int i = 0; i < wn.people_count; i++) {
        std::string next = s + (i ? sep : "") + wn.people[i];
        char more[16];
        snprintf(more, sizeof more, "%s+%d", sep, wn.people_count - i - 1);
        std::string probe = i + 1 < wn.people_count ? next + more : next;
        if (i && f->CalcTextSizeA(fs, FLT_MAX, w, probe.c_str()).y > most) {
            snprintf(more, sizeof more, "%s+%d", sep, wn.people_count - i);
            return s + more;
        }
        s = next;
    }
    return s;
}

// people_fit, made again only when the width, the font or its size changes (the notes never change after start).
static const std::string &people_line(const UpdWhatsNew &wn, ImFont *f, float fs, float w) {
    static std::string line;
    static ImFont *k_font;
    static float k_fs = -1, k_w = -1;
    if (f != k_font || fs != k_fs || roundf(w) != k_w) line = people_fit(wn, f, fs, w), k_font = f, k_fs = fs, k_w = roundf(w);
    return line;
}

// The notes pane of What's new: the sections, scrolled by the wheel, L / R and Page Up / Page Down.
static void wn_notes(const UpdWhatsNew &wn, ImVec2 size, float scale, bool game) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(roundf(20 * scale), roundf(14 * scale)));
    if (game) ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.04f, 0.06f, 0.10f, 0.55f));
    // never in the D-pad order (a scrollable child is, even with NoNav): A does nothing there, and a held Down would
    // carry the cursor off the Credits link onto it; L / R, the wheel and Page Up / Down scroll it
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::BeginChild("##wn_notes", size, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoNav);
    if (g_wn_new) ImGui::SetScrollY(0);
    float step = size.y * 0.8f;
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1) || ImGui::IsKeyPressed(ImGuiKey_PageDown)) ImGui::SetScrollY(ImGui::GetScrollY() + step);
    if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1) || ImGui::IsKeyPressed(ImGuiKey_PageUp)) ImGui::SetScrollY(ImGui::GetScrollY() - step);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float width = ImGui::GetContentRegionAvail().x;
    ImU32 text = game ? look::kText : ImGui::GetColorU32(ImGuiCol_Text);
    // laid out once per width, look, font size and menu language (the notes never change after start)
    static NotesMd notes;
    static float k_width = -1, k_font = -1;
    static int k_game = -1;
    static const char *k_lang;
    if (roundf(width) != k_width || ImGui::GetFontSize() != k_font || (int)game != k_game || menu_lang() != k_lang) {
        NotesMdLook nl{ImGui::GetFont(), ImGui::GetFontSize() * 0.86f, scale, text, game ? IM_COL32(255, 255, 255, 255) : text,
                       game ? look::kLabel : IM_COL32(89, 219, 245, 255), game};
        notes_md_layout(notes, wn.notes ? wn.notes : "", width, nl);
        k_width = roundf(width), k_font = ImGui::GetFontSize(), k_game = game, k_lang = menu_lang();
    }
    notes_md_paint(dl, notes, p, dl->GetClipRectMin().y, dl->GetClipRectMax().y);
    ImGui::Dummy(ImVec2(width, notes.height));
    ImGui::EndChild();
    ImGui::PopItemFlag();
    if (game) ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

// One highlight card in the Game look: a slate plate (the cursor's rim and fill when it has the cursor), the title in
// white semibold, its line wrapped, and for a setting the "Try it" chip at the bottom. Returns true when chosen.
static bool wn_card(const UpdHighlight &h, int i, ImVec2 size, float scale, ImGuiID *id_out) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *f = ImGui::GetFont();
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + size.x, a.y + size.y);
    const bool button = g_wn_try_ok[i];
    bool chosen = false, foc = false, hov = false;
    if (button) {
        ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));   // the plate shows the cursor
        ImGui::PushID(i);
        chosen = ImGui::InvisibleButton("##wn_card", size, ImGuiButtonFlags_EnableNav);
        ImGui::PopID();
        ImGui::PopStyleColor();
        *id_out = ImGui::GetItemID();
        hov = ImGui::IsItemHovered();
        foc = ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible;
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    } else {
        ImGui::Dummy(size);
    }
    const float cut = roundf(10 * scale), m = roundf(16 * scale), fs = ImGui::GetFontSize();
    look::row_plate(dl, a, b, cut, scale, foc, hov);
    float y = a.y + roundf(14 * scale);
    const float tw = size.x - m * 2;
    dl->AddText(f, fs, ImVec2(a.x + m, y), look::kText, h.title, nullptr, tw);
    dl->AddText(f, fs, ImVec2(a.x + m + fmaxf(roundf(0.5f * scale), 1.0f), y), look::kText, h.title, nullptr, tw);   // semibold
    y += f->CalcTextSizeA(fs, FLT_MAX, tw, h.title).y + roundf(8 * scale);
    const float bs = roundf(fs * 0.86f);
    dl->PushClipRect(a, ImVec2(b.x, b.y - (button ? roundf(46 * scale) : roundf(8 * scale))), true);
    dl->AddText(f, bs, ImVec2(a.x + m, y), IM_COL32(200, 212, 224, 255), g_wn_text[i], nullptr, tw);
    dl->PopClipRect();
    if (button) {   // the chip: label cyan, slanted, at the bottom left (as the mock-ups' "Try it ▸")
        const char *t = menu_text(UI_WN_TRY);
        const ImVec2 ts = f->CalcTextSizeA(bs, FLT_MAX, 0, t);
        const float ch = roundf(bs * 1.5f), sl = roundf(8 * scale), ax = roundf(bs * 0.32f);
        const ImVec2 ca(a.x + m, b.y - roundf(14 * scale) - ch), cb(ca.x + ts.x + sl * 2 + ax * 2 + roundf(10 * scale), ca.y + ch);
        look::slant(dl, ca, cb, sl, foc || hov ? look::kRim : look::kLabel);
        dl->AddText(f, bs, ImVec2(ca.x + sl, roundf(ca.y + (ch - ts.y) * 0.5f)), look::kCapText, t);
        const float tx = ca.x + sl + ts.x + roundf(6 * scale), cy = (ca.y + cb.y) * 0.5f;
        dl->AddTriangleFilled(ImVec2(tx, cy - ax), ImVec2(tx, cy + ax), ImVec2(tx + ax, cy), look::kCapText);
    }
    return chosen;
}

void upd_ui_whats_new(uint32_t w, uint32_t h, float scale, bool pad) {
    const UpdWhatsNew *wnp = upd_whats_new();
    if (!g_wn || !wnp) {
        g_wn = false;
        return;
    }
    const UpdWhatsNew &wn = *wnp;
    const bool game = look::on();
    catcher(w, h);
    const float ww = fminf(w * 0.80f, 1240 * scale), wh = fminf(h * 0.80f, 760 * scale);
    ImGui::SetNextWindowPos(ImVec2(w * 0.5f, h * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(ww, wh), ImGuiCond_Always);
    ImGui::SetNextWindowFocus();
    ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, game ? ImVec4(0, 0, 0, 0) : ImVec4(bg.x, bg.y, bg.z, 1));
    ImGui::Begin("##whats_new", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleColor();
    const ImGuiStyle &gs = ImGui::GetStyle();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *f = ImGui::GetFont();
    const ImVec2 a = ImGui::GetWindowPos(), b(a.x + ww, a.y + wh);
    char title[96];
    snprintf(title, sizeof title, menu_text(UI_WN_TITLE), wn.version);
    const float fs = ImGui::GetFontSize(), pad_x = roundf(28 * scale);
    char thanks[160];
    snprintf(thanks, sizeof thanks, menu_text(UI_WN_THANKS), wn.version);
    int first_try = -1;
    for (int i = 0; i < wn.highlight_count && first_try < 0; i++)
        if (g_wn_try_ok[i]) first_try = i;
    int chosen = -1;
    bool close = false, credits = false;
    ImGuiID first_id = 0;   // the first Try it, else the Credits link: it holds the cursor (see below)
    ImGuiID credits_id = 0;
    bool credits_focused = false;   // the cursor is on the Credits link: the footer's A names it

    if (game) {
        look::plate(dl, a, b, roundf(18 * scale), (look::kBody & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 255));
        const float th = roundf(40 * scale), slant = roundf(26 * scale);
        const ImVec2 ts = ImGui::CalcTextSize(title);
        look::title_tab(dl, a, ImVec2(a.x + roundf(26 * scale) + ts.x + roundf(46 * scale), a.y + th), slant, look::kTitleTab);
        dl->AddText(ImVec2(a.x + roundf(26 * scale), roundf(a.y + (th - ts.y) * 0.5f)), look::kText, title);
        dl->AddLine(ImVec2(a.x, a.y + th - 0.5f), ImVec2(b.x, a.y + th - 0.5f), look::kRule, 1.0f);
        float y = th + roundf(22 * scale);
        const float inner = ww - pad_x * 2, foot = ImGui::GetFrameHeight() + roundf(24 * scale);
        // the highlights, three to a row; a card is as tall as its row's longest text needs
        const int per_row = 3;
        const float gap = roundf(18 * scale), cw = (inner - gap * (per_row - 1)) / per_row;
        const float tw = cw - roundf(32 * scale), bs = roundf(fs * 0.86f);
        for (int r0 = 0; r0 < wn.highlight_count; r0 += per_row) {
            float chh = 0;
            bool any_try = false;
            for (int i = r0; i < wn.highlight_count && i < r0 + per_row; i++) {
                const UpdHighlight &hl = wn.highlight[i];
                float hh = f->CalcTextSizeA(fs, FLT_MAX, tw, hl.title).y + roundf(8 * scale) +
                           f->CalcTextSizeA(bs, FLT_MAX, tw, g_wn_text[i]).y;
                chh = fmaxf(chh, hh);
                any_try |= g_wn_try_ok[i];
            }
            chh = fminf(chh, roundf(fs * 7.5f)) + roundf(28 * scale) + (any_try ? roundf(46 * scale) : 0);
            for (int i = r0; i < wn.highlight_count && i < r0 + per_row; i++) {
                ImGui::SetCursorPos(ImVec2(pad_x + (i - r0) * (cw + gap), y));
                ImGuiID id = 0;
                if (wn_card(wn.highlight[i], i, ImVec2(cw, chh), scale, &id)) chosen = i;
                if (i == first_try) first_id = id;
            }
            y += chh + gap;
        }
        // the contributors: their own strip, names in white on the release's thanks line
        if (wn.people_count) {
            const float m = roundf(16 * scale), lw = inner - m * 2;
            const std::string &people = people_line(wn, f, fs, lw);
            const float nh = f->CalcTextSizeA(fs, FLT_MAX, lw, people.c_str()).y;
            const float sh = roundf(12 * scale) + roundf(bs * 1.3f) + nh + roundf(12 * scale);
            const ImVec2 pa(a.x + pad_x, a.y + y), pb(pa.x + inner, pa.y + sh);
            // the whole strip is the link to the Credits tab (its chip at the top right, as a card's Try it)
            ImGui::SetCursorPos(ImVec2(pad_x, y));
            ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
            credits = ImGui::InvisibleButton("##wn_credits", ImVec2(inner, sh), ImGuiButtonFlags_EnableNav);
            ImGui::PopStyleColor();
            credits_id = ImGui::GetItemID();
            const bool hov = ImGui::IsItemHovered(), foc = ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible;
            credits_focused = foc;
            if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            look::row_plate(dl, pa, pb, roundf(10 * scale), scale, foc, hov);
            dl->AddRectFilled(ImVec2(pa.x, pa.y + roundf(10 * scale)), ImVec2(pa.x + roundf(4 * scale), pb.y - roundf(10 * scale)), look::kPill);
            {
                const char *t = menu_text(UI_MENU_TAB_CREDITS);
                const ImVec2 ts = f->CalcTextSizeA(bs, FLT_MAX, 0, t);
                const float ch = roundf(bs * 1.5f), sl = roundf(8 * scale), ax = roundf(bs * 0.32f);
                const ImVec2 cb(pb.x - m, pa.y + roundf(10 * scale) + ch), ca(cb.x - ts.x - sl * 2 - ax * 2 - roundf(10 * scale), cb.y - ch);
                look::slant(dl, ca, cb, sl, foc || hov ? look::kRim : look::kLabel);
                dl->AddText(f, bs, ImVec2(ca.x + sl, roundf(ca.y + (ch - ts.y) * 0.5f)), look::kCapText, t);
                const float tx = ca.x + sl + ts.x + roundf(6 * scale), cy = (ca.y + cb.y) * 0.5f;
                dl->AddTriangleFilled(ImVec2(tx, cy - ax), ImVec2(tx, cy + ax), ImVec2(tx + ax, cy), look::kCapText);
            }
            float ty = pa.y + roundf(12 * scale);
            dl->AddText(f, bs, ImVec2(pa.x + m, ty), look::kLabel, thanks);
            ty += roundf(bs * 1.3f);
            dl->AddText(f, fs, ImVec2(pa.x + m, ty), look::kText, people.c_str(), nullptr, lw);
            y += sh + gap;
        }
        // every change, by area
        if (wn.notes) {
            const float nh = wh - y - foot - roundf(8 * scale);
            if (nh > fs * 3) {
                ImGui::SetCursorPos(ImVec2(pad_x, y));
                wn_notes(wn, ImVec2(inner, nh), scale, true);
            }
        }
        // the footer's hints, right-aligned: A and what it does where the cursor is (Try it on a card, Credits on the
        // contributors' strip), L / R Scroll, B Close
        const UiTextId a_word = first_try >= 0 && !credits_focused ? UI_WN_TRY : UI_MENU_TAB_CREDITS;
        const bool a_hint = first_try >= 0 || wn.people_count;
        const char *k_a = pad ? "A" : "Enter", *k_l = pad ? "L" : "PgUp", *k_r = pad ? "R" : "PgDn", *k_b = pad ? "B" : "Esc";
        float hw = 0, g6 = roundf(6 * scale), g22 = roundf(22 * scale);
        if (a_hint) hw += look::cap_width(k_a, scale, pad) + g6 + ImGui::CalcTextSize(menu_text(a_word)).x + g22;
        if (wn.notes)
            hw += look::cap_width(k_l, scale, false) + g6 + look::cap_width(k_r, scale, false) + g6 +
                  ImGui::CalcTextSize(menu_text(UI_UPD_HINT_SCROLL)).x + g22;
        hw += look::cap_width(k_b, scale, pad) + g6 + ImGui::CalcTextSize(menu_text(UI_UPD_HINT_CLOSE)).x;
        float x = b.x - pad_x - hw, cy = b.y - foot * 0.5f - roundf(4 * scale);
        if (a_hint) hint(dl, x, cy, k_a, pad, a_word, scale);
        if (wn.notes) {
            x += look::cap(dl, x, cy, k_l, scale, false) + g6;
            hint(dl, x, cy, k_r, false, UI_UPD_HINT_SCROLL, scale);
        }
        hint(dl, x, cy, k_b, pad, UI_UPD_HINT_CLOSE, scale);
    } else {   // Classic: the same parts in plain ImGui, a Close button at the bottom
        ImGui::TextColored(ImVec4(0.35f, 0.86f, 0.96f, 1), "%s", title);
        ImGui::Separator();
        const float bottom = ImGui::GetFrameHeight() + gs.ItemSpacing.y * 2 + gs.WindowPadding.y;
        for (int i = 0; i < wn.highlight_count; i++) {
            const UpdHighlight &hl = wn.highlight[i];
            ImGui::PushID(i);
            ImGui::Bullet();
            ImGui::SameLine();
            ImGui::TextUnformatted(hl.title);
            if (g_wn_try_ok[i]) {
                ImGui::SameLine();
                if (ImGui::SmallButton(menu_text(UI_WN_TRY))) chosen = i;
                if (i == first_try) first_id = ImGui::GetItemID();
            }
            ImGui::Indent();
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("%s", g_wn_text[i]);
            ImGui::PopStyleColor();
            ImGui::Unindent();
            ImGui::PopID();
        }
        if (wn.people_count) {
            ImGui::Spacing();
            ImGui::TextColored(ImVec4(0.35f, 0.86f, 0.96f, 1), "%s", thanks);
            ImGui::SameLine();
            credits = ImGui::SmallButton(menu_text(UI_MENU_TAB_CREDITS));
            credits_id = ImGui::GetItemID();
            const std::string &people = people_line(wn, ImGui::GetFont(), ImGui::GetFontSize(), ImGui::GetContentRegionAvail().x);
            ImGui::TextWrapped("%s", people.c_str());
        }
        ImGui::Spacing();
        if (wn.notes) {
            float nh = ImGui::GetContentRegionAvail().y - bottom;
            if (nh > fs * 3) wn_notes(wn, ImVec2(ImGui::GetContentRegionAvail().x, nh), scale, false);
        }
        ImGui::SetCursorPosY(wh - ImGui::GetFrameHeight() - gs.WindowPadding.y);
        close = ImGui::Button(menu_text(UI_UPD_HINT_CLOSE), ImVec2(roundf(200 * scale), 0));
    }
    // The cursor stays in this window: at the opening, and whenever it is not on one of its items (F1 behind puts the
    // cursor on its first row when the title screen opens it, a frame after the window comes up; an A there would press
    // F1's Continue). With no Try it, the Credits link takes it; with neither (no contributors), nothing here takes A.
    ImGuiContext *g = ImGui::GetCurrentContext();
    if (!first_id) first_id = credits_id;
    if (first_id && (g_wn_new || g->NavWindow != ImGui::GetCurrentWindow() || !g->NavId)) {
        ImGui::SetFocusID(first_id, ImGui::GetCurrentWindow());
        // shown at once, whatever was used last: at the title screen nothing has been pressed yet, and with the cursor
        // hidden ImGui spends the first A on showing it, so Try it would take two presses
        if (g_wn_new) g->NavCursorVisible = true;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) close = true;
    g_wn_new = false;
    if (!g_wn_armed) {
        const bool down = ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown) || ImGui::IsKeyDown(ImGuiKey_Enter) ||
                          ImGui::IsKeyDown(ImGuiKey_Space) || ImGui::IsKeyDown(ImGuiKey_KeypadEnter);
        if (down) g_wn_up_since = -1;
        else if (g_wn_up_since < 0) g_wn_up_since = ImGui::GetTime();
        else if (ImGui::GetTime() - g_wn_up_since >= 0.4) g_wn_armed = true;
        if (!g_wn_armed) chosen = -1, credits = false;   // a press of the burst that was going on when it opened
    }
    ImGui::End();
    if (chosen >= 0) try_it(wn.highlight[chosen]);
    else if (credits) to_credits();
    else if (close) close_whats_new("closed");
}
