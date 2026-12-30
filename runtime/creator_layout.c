// The character creator's category list with room for 8 rows, made from the game's own layout as the game loads it.
//
// The list (the left column of every creator tab) is the layout ui/image/10020_avatarmake_parts04.wilay. It has seven
// row panes, mc_List01 to mc_List07, and the frame labels lay01 to lay05 that size the window for 3 to 7 rows, so a tab
// with 8 categories can't show them all. While a caller wants the 8-row list (creator_layout_want_when, or
// creator_layout_want: XCX_TEST_CREATOR_LAYOUT in a test run) and the game asks for that file, the runtime serves a copy
// that creator_layout_file makes from the game's own copy (rom_archive_find) with:
//
// - a pane mc_List08 (one more instance of the row symbol, on its own track of mc_Top's timeline),
// - lay06: rows 1 to 7 where lay05 has them and mc_List08 below them, the window and its blur one row taller,
// - lay07: the same window, mc_List08 on top and rows 1 to 7 one row down.
//
// lay01 to lay05 show what they showed before (lay05's last frame moves from 25 to 24, where nothing changes), so the
// other tabs, which use the same layout, look as before. The widget keeps its 7 interactive rows: the caller plays lay06
// or lay07 and draws the row its 7-row window leaves out into mc_List08 (docs/creator-layout.md, "Using the 8th row").
//
// The edit appends new data at the end of the file and points the existing offsets at it; nothing in the file moves.
// Every read is checked against the file's size, and a file that is not the layout this expects (another game version,
// a mod's copy) is left alone: the game reads its own copy and the list scrolls as without the edit. The copy is made
// at the first load of each run (the edit appends a few KB to a 22 KB file) and written to <profile>/creator-layout/,
// named after a SHA-256 of the game's copy and VERSION; a file already there is replaced, never served unchecked. The
// format (LAGP, version 10003) is in docs/creator-layout.md.
#include "creator_layout.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fs.h"
#include "host.h"
#include "rom_archive.h"
#include "romfs_mods.h"
#include "sha256.h"
#include "platform/platform.h"

#define VERSION "creator-layout 1"   // part of the file name: a change to the edit makes a new file
#define KEY CREATOR_LAYOUT_KEY
#define PITCH 0.1386                 // row pitch of the list (the rows' y positions differ by this)
enum { F6 = 25, F7 = 30, END = 35 }; // first frames of lay06 and lay07, last frame of the timeline

typedef struct { uint8_t *d; size_t n, cap; int bad; } Lay;   // bad: a read or write fell outside the file

static uint32_t u32(Lay *l, size_t o) { uint32_t v = 0; if (o > l->n || l->n - o < 4) l->bad = 1; else memcpy(&v, l->d + o, 4); return v; }
static uint16_t u16(Lay *l, size_t o) { uint16_t v = 0; if (o > l->n || l->n - o < 2) l->bad = 1; else memcpy(&v, l->d + o, 2); return v; }
static uint8_t u8(Lay *l, size_t o) { if (o >= l->n) { l->bad = 1; return 0; } return l->d[o]; }
static float f32(Lay *l, size_t o) { uint32_t v = u32(l, o); float f; memcpy(&f, &v, 4); return f; }
static void w32(Lay *l, size_t o, uint32_t v) { if (o > l->n || l->n - o < 4) l->bad = 1; else memcpy(l->d + o, &v, 4); }
static void w16(Lay *l, size_t o, uint16_t v) { if (o > l->n || l->n - o < 2) l->bad = 1; else memcpy(l->d + o, &v, 2); }
static void wf(Lay *l, size_t o, float f) { uint32_t v; memcpy(&v, &f, 4); w32(l, o, v); }
static int range_ok(Lay *l, size_t o, size_t len) { if (o > l->n || l->n - o < len) { l->bad = 1; return 0; } return 1; }

// Room for len more bytes after padding to align; the offset they start at (0 and bad set when out of memory).
static size_t reserve(Lay *l, size_t len, size_t align) {
    size_t pos = (l->n + align - 1) / align * align;
    if (l->bad || len > (1u << 24) || pos + len > (1u << 26)) { l->bad = 1; return 0; }
    if (pos + len > l->cap) {
        size_t cap = l->cap ? l->cap : 4096;
        while (cap < pos + len) cap *= 2;
        uint8_t *d = realloc(l->d, cap);
        if (!d) { l->bad = 1; return 0; }
        l->d = d; l->cap = cap;
    }
    memset(l->d + l->n, 0, pos + len - l->n);
    l->n = pos + len;
    return pos;
}
// Appends bytes that are not in the file itself; the offset they start at.
static size_t app(Lay *l, const void *src, size_t len, size_t align) {
    size_t pos = reserve(l, len, align);
    if (!l->bad && len) memcpy(l->d + pos, src, len);
    return pos;
}
// Appends a copy of len bytes of the file at off followed by extra bytes; the offset they start at.
static size_t app_copy(Lay *l, size_t off, size_t len, const void *extra, size_t elen, size_t align) {
    if (!range_ok(l, off, len)) return 0;
    size_t pos = reserve(l, len + elen, align);
    if (l->bad) return 0;
    memmove(l->d + pos, l->d + off, len);   // the buffer may have moved: off is an offset, not a pointer
    if (elen) memcpy(l->d + pos + len, extra, elen);
    return pos;
}
static int cstr_is(Lay *l, size_t o, const char *s) {
    size_t k = strlen(s);
    return range_ok(l, o, k + 1) && !memcmp(l->d + o, s, k + 1);
}

// The track section (header word at 0x18): (offset, count) of 0x40-byte tracks at +4. A track: [0] key count, [1] u32
// key frames, [2] position values (2 floats each), [3] second channel values (scale pairs or colors), [6] and [7] one
// index byte per key into [2] and [3]; u16 channels at +0x30, u16 kind at +0x32, u32 last key frame at +0x34, u32 and
// u16 end frame at +0x38 and +0x3c. Offsets are relative to the section.
static size_t tsec(Lay *l) { return u32(l, 0x18); }
static size_t track(Lay *l, uint32_t i) {
    size_t b = tsec(l);
    if (i >= u32(l, b + 8)) { l->bad = 1; return 0; }
    size_t t = b + u32(l, b + 4) + 0x40 * (size_t)i;
    range_ok(l, t, 0x40);
    return t;
}
// The symbol section (header word at 0x3c): (offset, count) of 28-byte symbols: 0, children, labels, display list, rect
// items, frame info, name; all relative to the section.
static size_t ssec(Lay *l) { return u32(l, 0x3c); }
static uint32_t nsym(Lay *l) { return u32(l, ssec(l) + 4); }
static size_t symbol(Lay *l, uint32_t i) { return ssec(l) + u32(l, ssec(l)) + 28 * (size_t)i; }
static int sym_named(Lay *l, uint32_t i, const char *name) { return cstr_is(l, ssec(l) + u32(l, symbol(l, i) + 24), name); }
static int sym_by_name(Lay *l, const char *name) {
    uint32_t n = nsym(l);
    for (uint32_t i = 0; i < n && i < 4096 && !l->bad; i++) if (sym_named(l, i, name)) return (int)i;
    return -1;
}

// The key count of track t, checked against the room its per-key arrays need.
static uint32_t keys(Lay *l, size_t t) { uint32_t n = u32(l, t); if (n == 0 || n > 64) l->bad = 1; return n; }
// The position of key k (-1: the last) of track ti.
static void track_pos(Lay *l, uint32_t ti, int k, float *x, float *y) {
    size_t b = tsec(l), t = track(l, ti);
    uint32_t n = keys(l, t);
    uint8_t ix = u8(l, b + u32(l, t + 24) + (size_t)(k < 0 ? n - 1 : (uint32_t)k));
    size_t v = b + u32(l, t + 8) + 8 * (size_t)ix;
    *x = f32(l, v); *y = f32(l, v + 4);
}
static void set_end(Lay *l, size_t t, uint32_t frame) { w32(l, t + 0x34, frame); w32(l, t + 0x38, END); w16(l, t + 0x3c, END); }
// The key frames of track t, with one more frame at the end, appended; the new list's offset in the section.
static uint32_t frames_plus(Lay *l, size_t t, uint32_t n, uint32_t frame) {
    size_t b = tsec(l);
    return (uint32_t)(app_copy(l, b + u32(l, t + 4), 4 * (size_t)n, &frame, 4, 4) - b);
}
// The n index bytes of a track at off (relative to the section) with one more byte, appended; the new offset.
static uint32_t bytes_plus(Lay *l, uint32_t off, uint32_t n, uint8_t more) {
    size_t b = tsec(l);
    return (uint32_t)(app_copy(l, b + off, n, &more, 1, 4) - b);
}

// A window track (position and scale, one scale pair per key): one more key with the scale's y set to y.
static void grow_scale(Lay *l, uint32_t ti, uint32_t frame, float y) {
    size_t b = tsec(l), t = track(l, ti);
    uint32_t n = keys(l, t);
    for (uint32_t k = 0; k < n; k++) if (u8(l, b + u32(l, t + 28) + k) != k) l->bad = 1;   // one scale pair per key, in order
    if (l->bad) return;
    float last[2] = {f32(l, b + u32(l, t + 12) + 8 * (size_t)(n - 1)), y};
    uint8_t ilast = u8(l, b + u32(l, t + 24) + n - 1);
    w32(l, t + 4, frames_plus(l, t, n, frame));
    w32(l, t + 12, (uint32_t)(app_copy(l, b + u32(l, t + 12), 8 * (size_t)n, last, 8, 4) - b));
    w32(l, t + 24, bytes_plus(l, u32(l, t + 24), n, ilast));
    w32(l, t + 28, bytes_plus(l, u32(l, t + 28), n, (uint8_t)n));
    w32(l, t, n + 1);
    set_end(l, t, frame);
}

// A row track: one more key with a new position and, where the track has a color channel, the color index color
// (-1: the last key's); kind >= 0 sets the track's key kind.
static void add_key(Lay *l, uint32_t ti, uint32_t frame, float x, float y, int color, int kind) {
    size_t b = tsec(l), t = track(l, ti);
    uint32_t n = keys(l, t);
    uint32_t nv = 0;
    for (uint32_t k = 0; k < n; k++) { uint32_t v = u8(l, b + u32(l, t + 24) + k) + 1u; if (v > nv) nv = v; }
    if (l->bad || nv > 255) { l->bad = 1; return; }
    float pos[2] = {x, y};
    w32(l, t + 4, frames_plus(l, t, n, frame));
    w32(l, t + 8, (uint32_t)(app_copy(l, b + u32(l, t + 8), 8 * (size_t)nv, pos, 8, 4) - b));
    w32(l, t + 24, bytes_plus(l, u32(l, t + 24), n, (uint8_t)nv));
    if (u16(l, t + 0x30) >= 2) {
        uint8_t c = color >= 0 ? (uint8_t)color : u8(l, b + u32(l, t + 28) + n - 1);
        w32(l, t + 28, bytes_plus(l, u32(l, t + 28), n, c));
    }
    w32(l, t, n + 1);
    set_end(l, t, frame);
    if (kind >= 0) w16(l, t + 0x32, (uint16_t)kind);
}

// A copy of row track src (position and color) with two key frames and y positions of its own; its index.
static uint32_t add_row_track(Lay *l, uint32_t src, const uint32_t fr[2], const float ys[2]) {
    size_t b = tsec(l), o = b + u32(l, b + 4);
    uint32_t n = u32(l, b + 8);
    size_t s = track(l, src);
    if (l->bad || n > 1024) { l->bad = 1; return 0; }
    uint8_t rec[0x40];
    memcpy(rec, l->d + s, 0x40);
    uint32_t v0; memcpy(&v0, rec + 8, 4);
    float x = f32(l, b + v0);
    uint32_t w;
    w = 2; memcpy(rec, &w, 4);
    w = (uint32_t)(app(l, fr, 8, 4) - b); memcpy(rec + 4, &w, 4);
    float vals[4] = {x, ys[0], x, ys[1]};
    w = (uint32_t)(app(l, vals, 16, 4) - b); memcpy(rec + 8, &w, 4);
    w = fr[1]; memcpy(rec + 0x34, &w, 4);
    w = END; memcpy(rec + 0x38, &w, 4);
    uint16_t e16 = END; memcpy(rec + 0x3c, &e16, 2);
    w32(l, b + 4, (uint32_t)(app_copy(l, o, 0x40 * (size_t)n, rec, 0x40, 16) - b));
    w32(l, b + 8, n + 1);
    return n;
}

// The parent symbol gets one more child (on track), display slot (instance inst) and row slot; a new symbol name is a
// copy of template; the instance table and its index list get one more entry.
static void add_row_instance(Lay *l, uint32_t parent, uint32_t trk, uint32_t inst, uint32_t tmpl, const char *name) {
    size_t B = ssec(l);
    size_t cb = B + u32(l, symbol(l, parent) + 4);
    uint32_t io = u32(l, cb), ic = u32(l, cb + 4);
    if (ic < 3 || ic > 256) { l->bad = 1; return; }
    uint32_t child[2] = {u32(l, cb + io + 16), (trk << 16) | 0xffff};   // the rows' flags (child 2 is the first row)
    size_t pos = app_copy(l, cb + io, 8 * (size_t)ic, child, 8, 4);
    w32(l, cb, (uint32_t)(pos - cb));
    w32(l, cb + 4, ic + 1);
    size_t a = B + u32(l, symbol(l, parent) + 12);   // display list: (count, offset) of 12-byte slots, then of the row slots' u16s
    uint32_t sn = u32(l, a), so = u32(l, a + 4), mn = u32(l, a + 8), mo = u32(l, a + 12);
    if (sn > 256 || mn > 256) { l->bad = 1; return; }
    uint8_t slot[12] = {0};
    uint16_t s16 = (uint16_t)sn;
    memcpy(slot + 4, &s16, 2); memcpy(slot + 6, &s16, 2); memcpy(slot + 8, &inst, 4);
    pos = app_copy(l, a + so, 12 * (size_t)sn, slot, 12, 4);
    w32(l, a, sn + 1);
    w32(l, a + 4, (uint32_t)(pos - a));
    pos = app_copy(l, a + mo, 2 * (size_t)mn, &s16, 2, 4);
    w32(l, a + 8, mn + 1);
    w32(l, a + 12, (uint32_t)(pos - a));
    uint32_t n = nsym(l);
    size_t so2 = B + u32(l, B);
    uint8_t ent[28];
    if (!range_ok(l, symbol(l, tmpl), 28)) return;
    memcpy(ent, l->d + symbol(l, tmpl), 28);
    uint32_t nm = (uint32_t)(app(l, name, strlen(name) + 1, 4) - B);
    memcpy(ent + 24, &nm, 4);
    w32(l, B, (uint32_t)(app_copy(l, so2, 28 * (size_t)n, ent, 28, 4) - B));
    w32(l, B + 4, n + 1);
    size_t it = B + u32(l, B + 8);   // instance table: 8-word header (count at word 2), then that many 8-word records
    uint32_t total = u32(l, it + 8);
    if (total == 0 || total > 256 || !range_ok(l, it, 32 + 32 * (size_t)total)) { l->bad = 1; return; }
    uint8_t last[32];   // the last record once more (copied out first: the append may move the buffer)
    memcpy(last, l->d + it + 32 * (size_t)total, 32);
    size_t tbl = app_copy(l, it, 32 + 32 * (size_t)total, last, 32, 4);
    if (l->bad) return;
    w32(l, tbl + 8, total + 1);
    w32(l, tbl + 32, u32(l, tbl + 32) + 1);       // record 0, words 0 and 2
    w32(l, tbl + 40, u32(l, tbl + 40) + 1);
    w32(l, B + 8, (uint32_t)(tbl - B));
    size_t u3 = B + u32(l, B + 12);
    uint16_t more[2] = {(uint16_t)(total + 1), 0};
    w32(l, B + 12, (uint32_t)(app_copy(l, u3, 2 * (size_t)total, more, 4, 4) - B));
}

// The frame labels of a symbol: at a, (1, offset, count) of 44-byte records: u1, u2, id, data offset, kind, name
// offset (from the data), f32 length in seconds, 4 words; the data of a range label is u16s with the first and last
// frame at +12 and +14. The record named name; 0 when there is none.
static size_t label(Lay *l, uint32_t sym, const char *name, size_t *a_out) {
    size_t a = ssec(l) + u32(l, symbol(l, sym) + 8);
    uint32_t ao = u32(l, a + 4), ac = u32(l, a + 8);
    *a_out = a;
    for (uint32_t k = 0; k < ac && k < 256 && !l->bad; k++) {
        size_t r = a + ao + 44 * (size_t)k;
        if (!range_ok(l, r, 44)) return 0;
        if (cstr_is(l, a + u32(l, r + 12) + u32(l, r + 20), name)) return r;
    }
    return 0;
}
static void set_label(Lay *l, uint32_t sym, const char *name, uint16_t first, uint16_t last) {
    size_t a, r = label(l, sym, name, &a);
    if (!r) { l->bad = 1; return; }
    size_t d = a + u32(l, r + 12);
    w16(l, d + 12, first); w16(l, d + 14, last);
    wf(l, r + 24, (float)((last - first) / 30.0));
}
static void add_label(Lay *l, uint32_t sym, const char *src, const char *name, uint16_t first, uint16_t last) {
    size_t a, r = label(l, sym, src, &a);
    if (!r) { l->bad = 1; return; }
    uint32_t ao = u32(l, a + 4), ac = u32(l, a + 8), id = 0, g5 = u32(l, r + 20);
    if (ac > 256) { l->bad = 1; return; }
    for (uint32_t k = 0; k < ac && !l->bad; k++) { uint32_t v = u32(l, a + ao + 44 * (size_t)k + 8); if (v > id) id = v; }
    if (g5 < 16 || g5 > 256 || l->bad) { l->bad = 1; return; }
    uint8_t rec[44];
    memcpy(rec, l->d + r, 44);
    size_t dpos = app_copy(l, a + u32(l, r + 12), g5, name, strlen(name) + 1, 4);
    if (l->bad) return;
    w16(l, dpos + 12, first); w16(l, dpos + 14, last);
    uint32_t w = id + 1; memcpy(rec + 8, &w, 4);
    w = (uint32_t)(dpos - a); memcpy(rec + 12, &w, 4);
    float len = (float)((last - first) / 30.0); memcpy(rec + 24, &len, 4);
    w32(l, a + 4, (uint32_t)(app_copy(l, a + ao, 44 * (size_t)ac, rec, 44, 4) - a));
    w32(l, a + 8, ac + 1);
}

uint8_t *creator_layout_edit(const uint8_t *data, size_t n, size_t *out_n, const char **why) {
    Lay L = {0}, *l = &L;
    *why = NULL;
    if (n < 0x40 || n > (1u << 24) || memcmp(data, "LAGP", 4)) { *why = "not a LAGP layout"; return NULL; }
    if (!(l->d = malloc(n))) { *why = "out of memory"; return NULL; }
    memcpy(l->d, data, n);
    l->n = l->cap = n;
#define FAIL(s) do { *why = (s); free(l->d); return NULL; } while (0)
    if (u32(l, 4) != 10003) FAIL("not a LAGP 10003 layout");
    int top = sym_by_name(l, "mc_Top"), tmpl = sym_by_name(l, "mc_List06");
    if (top < 0 || tmpl < 0) FAIL("no mc_Top or mc_List06: not the expected layout");
    if (sym_by_name(l, "mc_List08") >= 0) FAIL("the layout has mc_List08 already");
    size_t a;
    static const char *const lay[5] = {"lay01", "lay02", "lay03", "lay04", "lay05"};
    for (int k = 0; k < 5; k++) if (!label(l, (uint32_t)top, lay[k], &a)) FAIL("no lay01 to lay05: not the expected layout");
    size_t cb = ssec(l) + u32(l, symbol(l, (uint32_t)top) + 4);
    uint32_t io = u32(l, cb), ic = u32(l, cb + 4), kids[9];
    if (ic != 9) FAIL("mc_Top has another number of children: not the expected layout");
    for (uint32_t k = 0; k < 9; k++) kids[k] = u32(l, cb + io + 8 * (size_t)k + 4) >> 16;   // window, blur, rows 7 (bottom) to 1 (top)
    if (l->bad) FAIL("the layout is shorter than its offsets");
    uint32_t win = kids[0], blur = kids[1], row7 = kids[2], row1 = kids[8];
    float hx, hy, sx, sy, x1, y1;
    track_pos(l, row7, 0, &hx, &hy);    // hidden (first key) and shown (last key) place of row 7
    track_pos(l, row7, -1, &sx, &sy);
    track_pos(l, row1, -1, &x1, &y1);
    // mc_List08: hidden until lay06, then under row 7; in lay07 in row 1's place
    const uint32_t fr[2] = {0, F6};
    const float ys[2] = {(float)(hy + PITCH), (float)(sy + PITCH)};
    uint32_t nt = add_row_track(l, row7, fr, ys);
    add_key(l, nt, F7, x1, y1, 1, -1);
    add_row_instance(l, (uint32_t)top, nt, 7, (uint32_t)tmpl, "mc_List08");
    // window and blur: one row taller (their scale grows by the same step from row to row)
    uint32_t wb[2] = {win, blur};
    for (int k = 0; k < 2 && !l->bad; k++) {
        size_t t = track(l, wb[k]);
        uint32_t nk = keys(l, t);
        if (nk < 2) FAIL("a window track with fewer than two keys");
        size_t sc = tsec(l) + u32(l, t + 12);
        float y5 = f32(l, sc + 8 * (size_t)(nk - 1) + 4), y4 = f32(l, sc + 8 * (size_t)(nk - 2) + 4);
        float y = (float)(2.0 * y5 - y4);
        grow_scale(l, wb[k], F6, y);
        grow_scale(l, wb[k], F7, y);
    }
    // rows 1 to 7: in place for lay06, one row down for lay07 (a row with a single key gets the rows' key kind)
    for (int k = 2; k < 9 && !l->bad; k++) {
        float x, y;
        track_pos(l, kids[k], -1, &x, &y);
        add_key(l, kids[k], F6, x, y, -1, u16(l, track(l, kids[k]) + 0x32) == 3 ? 0 : -1);
        add_key(l, kids[k], F7, x, (float)(y + PITCH), -1, -1);
    }
    set_label(l, (uint32_t)top, "lay05", 20, F6 - 1);
    add_label(l, (uint32_t)top, "lay05", "lay06", F6, F7 - 1);
    add_label(l, (uint32_t)top, "lay05", "lay07", F7, END);
    size_t fi = ssec(l) + u32(l, symbol(l, (uint32_t)top) + 20);   // frame info: (last frame, 0, last key frame, -1, 1)
    size_t r = fi + u32(l, fi);
    w32(l, r, END - 1);
    w32(l, r + 8, F7);
    if (l->bad) FAIL("the layout is not laid out as expected");
#undef FAIL
    *out_n = l->n;
    return l->d;
}

// ---- serving

static PlatMutex lock = PLAT_MUTEX_INIT;
static volatile int state;     // 0 not made yet, 1 made (path, set before state), -1 can't be made this run
static char path[ROMFS_MOD_PATH_CAP];
static volatile int wanted;    // creator_layout_want
static int (*wanted_when)(void);   // creator_layout_want_when; atomic

// 1 made, 0 not yet (the RomFS isn't mounted: asked again at the next load), -1 not this run
static int make(void) {
    size_t gn = 0, en = 0;
    int lasting = 0;
    uint8_t *game = rom_archive_find(KEY, &gn, &lasting);
    if (!game) {
        if (lasting) rt_log("creator layout: the 8-row list is off: the game's archive has no %s", KEY);
        return lasting ? -1 : 0;
    }
    Sha256 s;
    uint8_t dg[32];
    sha256_init(&s);
    sha256_update(&s, (const uint8_t *)VERSION, sizeof VERSION);
    sha256_update(&s, game, gn);
    sha256_final(&s, dg);
    const char *dir = rt_config()->profile;
    char folder[ROMFS_MOD_PATH_CAP];
    if (!dir || snprintf(folder, sizeof folder, "%s/creator-layout", dir) >= (int)sizeof folder ||
        snprintf(path, sizeof path, "%s/parts04-%02x%02x%02x%02x%02x%02x%02x%02x.wilay", folder, dg[0], dg[1], dg[2], dg[3], dg[4], dg[5], dg[6], dg[7]) >= (int)sizeof path) {
        free(game);
        rt_log("creator layout: the 8-row list is off: no room for the profile path");
        return -1;
    }
    const char *why;
    uint8_t *ed = creator_layout_edit(game, gn, &en, &why);
    free(game);
    if (!ed) { rt_log("creator layout: the 8-row list is off: %s", why); return -1; }
    // the copy a run before made from the same game file and edit: kept when it holds the same bytes (checked, never
    // served unchecked), so the creator's first open normally pays no write and no flush
    uint64_t on = 0;
    uint8_t *had = plat_file_read(path, &on);
    int same = had && on == en && !memcmp(had, ed, en);
    free(had);
    int ok = same;
    if (!same) {
        plat_file_mkdir_p(folder);
        ok = plat_file_write_atomic(path, ed, en);
    }
    free(ed);
    rt_log(!ok ? "creator layout: the 8-row list is off: %s can't be written"
           : same ? "creator layout: the 8-row list uses %s (checked)" : "creator layout: the 8-row list made %s", path);
    return ok ? 1 : -1;
}

// For key-like file names: the list's layout, and no enabled mod has it (a mod's copy, whole or patched, wins). This is
// the one place that decides it: the claim and the open both ask here.
static int is_ours(const char *file) {
    if (!file) return 0;
    // the key as the archive has it: no mount, no leading '/', lowercase (as romfs_mods.c and region_layout.c make it)
    const char *p = strchr(file, ':');
    p = p ? p + 1 : file;
    while (*p == '/' || *p == '\\') p++;
    char key[sizeof KEY];
    size_t kn = strlen(p);
    if (kn != sizeof KEY - 1) return 0;
    for (size_t i = 0; i <= kn; i++) key[i] = p[i] == '\\' ? '/' : (char)tolower((unsigned char)p[i]);
    return !strcmp(key, KEY) && !romfs_mod_file(key, NULL, 0);
}

// The open (fs_host.c) serves the copy whenever it is made, whatever wanted says now: a rom:/ path for the layout
// reaches the open only after a claim, so turning the 8-row list off between the claim and the open still finds a file.
int creator_layout_file(const char *file, char *out, size_t cap) {
    if (__atomic_load_n(&state, __ATOMIC_ACQUIRE) != 1 || !is_ours(file)) return 0;
    plat_mutex_lock(&lock);
    int ok = state == 1 && (!out || snprintf(out, cap, "%s", path) < (int)cap);
    plat_mutex_unlock(&lock);
    return ok;
}

// The claim (romfs_mods.c romfs_mod_declines): only while wanted, and only once the copy is made, so the game never
// opens a rom:/ path with nothing behind it. The first claim makes the copy, on the thread that looks the file up.
static int claims(const char *key) {
    int (*when)(void) = __atomic_load_n(&wanted_when, __ATOMIC_ACQUIRE);
    if ((!__atomic_load_n(&wanted, __ATOMIC_RELAXED) && !when) || !is_ours(key)) return 0;
    if (!__atomic_load_n(&wanted, __ATOMIC_RELAXED) && !when()) return 0;   // asked for the list's layout alone
    plat_mutex_lock(&lock);
    if (!state) __atomic_store_n(&state, make(), __ATOMIC_RELEASE);
    int ok = state == 1;
    plat_mutex_unlock(&lock);
    return ok;
}

void creator_layout_want_when(int (*asked)(void)) {
    __atomic_store_n(&wanted_when, asked, __ATOMIC_RELEASE);
    romfs_mods_claim_also(claims);
}

void creator_layout_want(int on) {
    if (on) romfs_mods_claim_also(claims);   // adding it again does nothing
    __atomic_store_n(&wanted, on ? 1 : 0, __ATOMIC_RELAXED);
}
