// The main menu's list layout with a tenth sub-list row, made from the game's own layout as the game loads it
// (XCX DE 2.0.0). Once a save has a Skell the Party list's nine game rows are all shown, and the layout has nine row
// panes; a mod's page in that list (mod_screen.h) needs a tenth. docs/menu-rows.md has the layout's numbers.
//
// The sub-list is the symbol mc_SubMenuTitle with nine children mc_SubMenuTitle09 .. 01, each at a fixed place 0.025
// apart; its line is mc_FrameSub, four pictures of which the labels lay01 .. lay09 show one. The copy has:
//   - a symbol and instance mc_SubMenuTitle10 (the 09 row once more) on a track of its own, one row further down;
//   - a label lay10 after the timeline's last frame, where two of the pictures make a line of ten.
// lay01 .. lay09 and "non" show what they showed. The format is in docs/creator-layout.md; as there, new data goes to
// the end of the file and the existing offsets point at it, every read is checked, and a file that is not the layout
// this expects is left alone (the game reads its own copy, and the mod's row hides itself when the nine rows are full).
// Symbols are numbered in the order the tree is walked, and the display lists and the instance table use the same
// numbers, so the new one goes in after mc_SubMenuTitle's other children and the later ones move up by one.
#include "party_layout.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fs.h"
#include "host.h"
#include "rom_archive.h"
#include "romfs_mods.h"
#include "platform/platform.h"

#define KIDS 9                      // rows the game's layout has
#define PITCH 0.025f                // row pitch, in fractions of the screen's width
#define END 50                      // the line's last frame in the game's file
#define F10 (END + 1)               // lay10's first frame
#define NEW_END (END + 6)

typedef struct { uint8_t *d; size_t n, cap; int bad; } Lay;   // bad: a read or write fell outside the file

static int in(Lay *l, size_t o, size_t len) { if (o > l->n || l->n - o < len) { l->bad = 1; return 0; } return 1; }
static uint32_t u32(Lay *l, size_t o) { uint32_t v = 0; if (in(l, o, 4)) memcpy(&v, l->d + o, 4); return v; }
static uint16_t u16(Lay *l, size_t o) { uint16_t v = 0; if (in(l, o, 2)) memcpy(&v, l->d + o, 2); return v; }
static float f32(Lay *l, size_t o) { uint32_t v = u32(l, o); float f; memcpy(&f, &v, 4); return f; }
static void w32(Lay *l, size_t o, uint32_t v) { if (in(l, o, 4)) memcpy(l->d + o, &v, 4); }
static void w16(Lay *l, size_t o, uint16_t v) { if (in(l, o, 2)) memcpy(l->d + o, &v, 2); }
static int is(Lay *l, size_t o, const char *s) { size_t k = strlen(s) + 1; return in(l, o, k) && !memcmp(l->d + o, s, k); }

// Appends len bytes (src NULL: zeros) at a multiple of 4; where they start. src must not point into the file.
static size_t app(Lay *l, const void *src, size_t len) {
    size_t pos = (l->n + 3) & ~(size_t)3;
    if (l->bad || len > (1u << 20) || pos + len > (1u << 24)) { l->bad = 1; return 0; }
    if (pos + len > l->cap) {
        size_t cap = (pos + len) * 2;
        uint8_t *d = realloc(l->d, cap);
        if (!d) { l->bad = 1; return 0; }
        l->d = d; l->cap = cap;
    }
    memset(l->d + l->n, 0, pos + len - l->n);
    if (src) memcpy(l->d + pos, src, len);
    l->n = pos + len;
    return pos;
}
// Appends the file's count records of size bytes at off with rec put in at place at (count: after the last).
static size_t app_with(Lay *l, size_t off, uint32_t count, size_t size, uint32_t at, const void *rec) {
    if (count > 4096 || at > count || !in(l, off, count * size)) { l->bad = 1; return 0; }
    size_t pos = app(l, NULL, (count + 1) * size);
    if (l->bad) return 0;
    memcpy(l->d + pos, l->d + off, at * size);
    memcpy(l->d + pos + at * size, rec, size);
    memcpy(l->d + pos + (at + 1) * size, l->d + off + at * size, (count - at) * size);
    return pos;
}

static size_t tsec(Lay *l) { return u32(l, 0x18); }   // tracks: (offset, count) of 0x40-byte records at +4
static size_t ssec(Lay *l) { return u32(l, 0x3c); }   // symbols: (offset, count) of 28-byte records at +0
static size_t symbol(Lay *l, uint32_t i) { return ssec(l) + u32(l, ssec(l)) + 28 * (size_t)i; }
static size_t part(Lay *l, uint32_t sym, int word) { return ssec(l) + u32(l, symbol(l, sym) + 4 * (size_t)word); }
static int sym_is(Lay *l, uint32_t i, const char *name) { return is(l, part(l, i, 6), name); }
static int find(Lay *l, const char *name) {
    uint32_t n = u32(l, ssec(l) + 4);
    for (uint32_t i = 0; i < n && i < 256 && !l->bad; i++) if (sym_is(l, i, name)) return (int)i;
    return -1;
}
static size_t track(Lay *l, uint32_t i) {
    size_t b = tsec(l);
    if (i >= u32(l, b + 8)) l->bad = 1;
    size_t t = b + u32(l, b + 4) + 0x40 * (size_t)i;
    in(l, t, 0x40);
    return t;
}
static uint32_t child_track(Lay *l, uint32_t sym, uint32_t k) {
    size_t c = part(l, sym, 1);
    if (k >= u32(l, c + 4)) l->bad = 1;
    return u32(l, c + u32(l, c) + 8 * (size_t)k + 4) >> 16;
}

// A label of a symbol (44-byte records); 0 when there is none with that name.
static size_t label(Lay *l, uint32_t sym, const char *name) {
    size_t a = part(l, sym, 2);
    uint32_t o = u32(l, a + 4), n = u32(l, a + 8);
    for (uint32_t k = 0; k < n && k < 256 && !l->bad; k++) {
        size_t r = a + o + 44 * (size_t)k;
        if (in(l, r, 44) && is(l, a + u32(l, r + 12) + u32(l, r + 20), name)) return r;
    }
    return 0;
}

// One more key for a picture of the line: shown from lay10's first frame on, rows rows further down.
static int show_again(Lay *l, size_t t, int rows) {
    size_t b = tsec(l);
    uint32_t n = u32(l, t), pos = b + u32(l, t + 8), color = b + u32(l, t + 12), frames = b + u32(l, t + 4);
    uint32_t ix[3] = {b + u32(l, t + 24), b + u32(l, t + 28), b + u32(l, t + 32)};
    uint32_t shown = 0, at[4];
    uint8_t place[4] = {0}, tint[4] = {0}, other[4] = {0};
    if (n < 2 || n > 3) return 0;
    while (shown < n && in(l, ix[1] + shown, 1) && u32(l, color + 4 * (size_t)l->d[ix[1] + shown]) != 0xffffffff) shown++;
    if (shown == n || l->bad || !in(l, ix[0], n) || !in(l, ix[1], n) || !in(l, ix[2], n)) return 0;
    for (uint32_t k = 0; k < n; k++) {
        at[k] = u32(l, frames + 4 * (size_t)k);
        if (l->d[ix[0] + k]) return 0;   // the pictures stand still
        tint[k] = l->d[ix[1] + k];
        other[k] = l->d[ix[2] + k];
    }
    at[n] = F10, place[n] = 1, tint[n] = tint[shown], other[n] = other[shown];
    const float x = f32(l, pos), y = f32(l, pos + 4), places[4] = {x, y, x, y + (float)rows * PITCH};
    w32(l, t, n + 1);
    w32(l, t + 4, (uint32_t)(app(l, at, 4 * (size_t)(n + 1)) - b));
    w32(l, t + 8, (uint32_t)(app(l, places, sizeof places) - b));
    w32(l, t + 24, (uint32_t)(app(l, place, 4) - b));
    w32(l, t + 28, (uint32_t)(app(l, tint, 4) - b));
    w32(l, t + 32, (uint32_t)(app(l, other, 4) - b));
    w32(l, t + 0x34, F10);
    return !l->bad;
}

// The line has a ring at each row, so it can't be stretched. lay10 shows two of its pictures end to end: the one with
// five rings (lay01 .. lay05) and, four rows down, the one with six (lay06); they share the fifth ring.
static int longer_line(Lay *l, uint32_t frame_sym) {
    size_t five = 0, six = 0;
    if (u32(l, part(l, frame_sym, 1) + 4) != 4) return 0;
    for (uint32_t k = 0; k < 4; k++) {
        size_t t = track(l, child_track(l, frame_sym, k));
        // place, color, and a value the pictures all have; the last frame
        if (l->bad || u32(l, t + 0x28) != 0x70500 || u16(l, t + 0x30) != 3 || u32(l, t + 0x38) != END) return 0;
        if (u32(l, t + 0x34) == 25) five = t;
        if (u32(l, t + 0x34) == 30) six = t;
        w32(l, t + 0x38, NEW_END);
        w16(l, t + 0x3c, NEW_END);
    }
    if (!five || !six || !show_again(l, five, 0) || !show_again(l, six, 4)) return 0;
    size_t info = part(l, frame_sym, 5);   // frame info: last frame, 0, last key frame
    info += u32(l, info);
    if (u32(l, info) != END - 1 || u32(l, info + 8) != 45) return 0;
    w32(l, info, NEW_END - 1);
    w32(l, info + 8, F10);
    return !l->bad;
}

static int add_lay10(Lay *l, uint32_t sym) {
    size_t a = part(l, sym, 2), r = label(l, sym, "lay09");
    if (!r || label(l, sym, "lay10")) return 0;
    uint32_t o = u32(l, a + 4), n = u32(l, a + 8), id = 0, head = u32(l, r + 20), v;
    for (uint32_t k = 0; k < n && k < 256; k++) if ((v = u32(l, a + o + 44 * (size_t)k + 8)) > id) id = v;
    uint8_t rec[44], data[64] = {0};
    size_t from = a + u32(l, r + 12);
    if (head < 16 || head > 48 || !in(l, from, head)) return 0;
    memcpy(rec, l->d + r, 44);
    memcpy(data, l->d + from, head);
    const uint16_t range[2] = {F10, NEW_END - 1};
    memcpy(data + 12, range, 4);
    memcpy(data + head, "lay10", 6);
    v = id + 1; memcpy(rec + 8, &v, 4);
    v = (uint32_t)(app(l, data, head + 8) - a); memcpy(rec + 12, &v, 4);
    v = (uint32_t)(app_with(l, a + o, n, 44, n, rec) - a);
    w32(l, a + 4, v);
    w32(l, a + 8, n + 1);
    return !l->bad;
}

// The instance table: a 32-byte header (count at word 2), then a record for each symbol but the root: children, the
// place of the first in the number list (for one without children where they would be), symbols below it, parent. The
// number list is the root's child, then each symbol's children, in the symbols' order.
static int number_list(Lay *l, uint32_t list, uint32_t added) {
    size_t B = ssec(l), it = B + u32(l, B + 8), nums = B + u32(l, B + 12);
    uint32_t n = u32(l, it + 8);
    if (!list || n + 1 != u32(l, B + 4) || n > 200 || u32(l, it) != 1 || !in(l, it, 32 + 32 * (size_t)n) || !in(l, nums, 2 * (size_t)n)) return 0;
    uint32_t rec[256][4];   // by the new numbers
    uint16_t out[256] = {1};
    for (uint32_t i = 1, to = 1; i <= n; i++, to++) {
        if (to == added) to++;
        for (int w = 0; w < 4; w++) rec[to][w] = u32(l, it + 32 * (size_t)i + 4 * (size_t)w);
        if (rec[to][3] >= added) rec[to][3]++;
    }
    rec[added][0] = rec[added][2] = 0, rec[added][3] = list;
    rec[list][0]++;
    for (uint32_t p = list, guard = 0; p && guard < 256; p = rec[p][3], guard++) {
        if (p > n + 1) return 0;
        rec[p][2]++;
    }
    n++;
    uint32_t used = 1;
    for (uint32_t s = 1; s <= n; s++) {
        rec[s][1] = used;
        for (uint32_t k = 2; k <= n; k++) if (rec[k][3] == s) { if (used >= n) return 0; out[used++] = (uint16_t)k; }
    }
    if (used != n) return 0;
    size_t tbl = app(l, NULL, 32 + 32 * (size_t)n);
    if (l->bad) return 0;
    memcpy(l->d + tbl, l->d + it, 32);
    w32(l, tbl + 8, n);
    for (uint32_t i = 1; i <= n; i++) for (int w = 0; w < 4; w++) w32(l, tbl + 32 * (size_t)i + 4 * (size_t)w, rec[i][w]);
    w32(l, B + 8, (uint32_t)(tbl - B));
    w32(l, B + 12, (uint32_t)(app(l, out, 2 * (size_t)n) - B));
    return !l->bad;
}

static int add_row(Lay *l, uint32_t list) {
    size_t B = ssec(l), b = tsec(l);
    uint32_t tmpl = list + 1, added = list + KIDS + 1, nsym = u32(l, B + 4);   // the rows follow their list: 09 .. 01
    if (added > nsym || !sym_is(l, tmpl, "mc_SubMenuTitle09") || !sym_is(l, added - 1, "mc_SubMenuTitle01")) return 0;
    // a track: the 09 row's, one row down
    size_t t = track(l, child_track(l, list, 0));
    uint8_t rec[0x40];
    if (l->bad || u32(l, t) != 1) return 0;
    const float place[2] = {f32(l, b + u32(l, t + 8)), f32(l, b + u32(l, t + 8) + 4) + PITCH};
    memcpy(rec, l->d + t, 0x40);
    uint32_t v = (uint32_t)(app(l, place, 8) - b), nt = u32(l, b + 8);
    memcpy(rec + 8, &v, 4);
    v = (uint32_t)(app_with(l, b + u32(l, b + 4), nt, 0x40, nt, rec) - b);
    w32(l, b + 4, v);
    w32(l, b + 8, nt + 1);
    // later symbols move up by one in the display lists: (flag 0 a symbol, slot, number, place among the symbols)
    for (uint32_t i = 0; i < nsym && !l->bad; i++) {
        size_t a = part(l, i, 3);
        if (!u32(l, symbol(l, i) + 12)) continue;
        for (uint32_t k = 0, n = u32(l, a); k < n && k < 256 && !l->bad; k++) {
            size_t e = a + u32(l, a + 4) + 12 * (size_t)k;
            uint16_t s = u16(l, e + 6);
            if (!u32(l, e) && s >= added && s < nsym) w16(l, e + 6, (uint16_t)(s + 1));
        }
    }
    // the list: one more child, display entry and symbol slot
    size_t c = part(l, list, 1), a = part(l, list, 3);
    const uint32_t child[2] = {u32(l, c + u32(l, c)), nt << 16 | 0xffff};
    if (u32(l, c + 4) != KIDS || u32(l, a) != KIDS || u32(l, a + 8) != KIDS) return 0;
    v = (uint32_t)(app_with(l, c + u32(l, c), KIDS, 8, KIDS, child) - c);
    w32(l, c, v);
    w32(l, c + 4, KIDS + 1);
    const uint16_t entry[6] = {0, 0, KIDS, (uint16_t)added, KIDS, 0}, slot = KIDS;
    v = (uint32_t)(app_with(l, a + u32(l, a + 4), KIDS, 12, KIDS, entry) - a);
    w32(l, a + 4, v);
    v = (uint32_t)(app_with(l, a + u32(l, a + 12), KIDS, 2, KIDS, &slot) - a);
    w32(l, a + 12, v);
    w32(l, a, KIDS + 1);
    w32(l, a + 8, KIDS + 1);
    if (!number_list(l, list, added)) return 0;
    // the symbol: the 09 row's record under its own name
    uint8_t sym[28];
    if (!in(l, symbol(l, tmpl), 28)) return 0;
    memcpy(sym, l->d + symbol(l, tmpl), 28);
    v = (uint32_t)(app(l, "mc_SubMenuTitle10", 18) - B);
    memcpy(sym + 24, &v, 4);
    v = (uint32_t)(app_with(l, symbol(l, 0), nsym, 28, added, sym) - B);
    w32(l, B, v);
    w32(l, B + 4, nsym + 1);
    return !l->bad;
}

uint8_t *party_layout_edit(const uint8_t *data, size_t n, size_t *out_n, const char **why) {
    Lay L = {0}, *l = &L;
    *why = NULL;
    if (n < 0x40 || n > (1u << 22) || memcmp(data, "LAGP", 4)) { *why = "not a LAGP layout"; return NULL; }
    if (!(l->d = malloc(n))) { *why = "out of memory"; return NULL; }
    memcpy(l->d, data, n);
    l->n = l->cap = n;
#define FAIL(s) do { *why = (s); free(l->d); return NULL; } while (0)
    if (u32(l, 4) != 10003) FAIL("not a LAGP 10003 layout");
    if (find(l, "mc_SubMenuTitle10") >= 0) FAIL("the layout has a tenth row already");
    int list = find(l, "mc_SubMenuTitle"), line = find(l, "mc_FrameSub");
    if (list < 0 || line < 0 || l->bad) FAIL("no mc_SubMenuTitle or mc_FrameSub: not the expected layout");
    if (!longer_line(l, (uint32_t)line)) FAIL("the list's line is not as expected");
    if (!add_lay10(l, (uint32_t)line)) FAIL("the list's labels are not as expected");
    if (!add_row(l, (uint32_t)list) || l->bad) FAIL("the list's rows are not as expected");
#undef FAIL
    *out_n = l->n;
    return l->d;
}

// ---- serving, as runtime/creator_layout.c does it

static PlatMutex lock = PLAT_MUTEX_INIT;
static volatile int state;     // 0 not made yet, 1 made (path, set before state), -1 can't be made this run
static char path[ROMFS_MOD_PATH_CAP];
static int asked;              // party_layout_init ran: set at boot, before the game's threads

static int make(void) {
    size_t gn = 0, en = 0;
    int lasting = 0;
    uint8_t *game = rom_archive_find(PARTY_LAYOUT_KEY, &gn, &lasting);
    if (!game) {
        if (lasting) rt_log("party layout: no tenth row: the game's archive has no %s", PARTY_LAYOUT_KEY);
        return lasting ? -1 : 0;
    }
    const char *dir = rt_config()->profile, *why;
    char folder[ROMFS_MOD_PATH_CAP];
    uint8_t *ed = party_layout_edit(game, gn, &en, &why);
    free(game);
    if (!ed) { rt_log("party layout: no tenth row: %s", why); return -1; }
    if (!dir || snprintf(folder, sizeof folder, "%s/party-layout", dir) >= (int)sizeof folder ||
        snprintf(path, sizeof path, "%s/mainmenu.wilay", folder) >= (int)sizeof path) {
        free(ed);
        rt_log("party layout: no tenth row: no room for the profile path");
        return -1;
    }
    // last run's copy is kept when it holds the same bytes, so a normal run writes nothing
    uint64_t on = 0;
    uint8_t *had = plat_file_read(path, &on);
    int ok = had && on == en && !memcmp(had, ed, en);
    free(had);
    if (!ok) {
        plat_file_mkdir_p(folder);
        ok = plat_file_write_atomic(path, ed, en);
    }
    free(ed);
    rt_log(ok ? "party layout: the main menu's list has a tenth row" : "party layout: no tenth row: the copy can't be written");
    return ok ? 1 : -1;
}

static int is_ours(const char *file) {
    if (!file) return 0;
    const char *p = strchr(file, ':');
    p = p ? p + 1 : file;
    while (*p == '/' || *p == '\\') p++;
    char key[sizeof PARTY_LAYOUT_KEY];
    if (strlen(p) != sizeof key - 1) return 0;
    for (size_t i = 0; i < sizeof key; i++) key[i] = p[i] == '\\' ? '/' : (char)tolower((unsigned char)p[i]);
    return !strcmp(key, PARTY_LAYOUT_KEY) && !romfs_mod_file(key, NULL, 0);
}

int party_layout_made(void) { return __atomic_load_n(&state, __ATOMIC_ACQUIRE) == 1; }

int party_layout_file(const char *file, char *out, size_t cap) {
    if (__atomic_load_n(&state, __ATOMIC_ACQUIRE) != 1 || !is_ours(file)) return 0;
    return !out || snprintf(out, cap, "%s", path) < (int)cap;   // path never changes once state is 1
}

static int claims(const char *key) {
    if (!is_ours(key)) return 0;
    plat_mutex_lock(&lock);
    if (!state) __atomic_store_n(&state, make(), __ATOMIC_RELEASE);
    int ok = state == 1;
    plat_mutex_unlock(&lock);
    return ok;
}

int party_layout_next_start(void) { return !asked && !romfs_mod_file(PARTY_LAYOUT_KEY, NULL, 0); }

void party_layout_init(void) { asked = 1, romfs_mods_claim_also(claims); }
