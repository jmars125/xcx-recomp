// runtime/avatar_hair.c and runtime/creator_ui.c on a made-up creator UI object, grid, category list, skeletons and hair
// models (tests/avatar_hair_check.py). Guest addresses are host addresses, so every game object is a host buffer.
// With the argument "off" (XCX_HAIR_FIT=0 set by the caller) only the fit's off switch is checked.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "avatar_beard.h"
#include "avatar_hair.h"
#include "cfg.h"
#include "creator_ui.h"
#include "host.h"
#include "platform/platform.h"

static uint64_t ticks;
uint64_t frame_step_ticks(void) { return ticks; }
static int logs, kept_logs;   // every line, and the "skeleton kept" ones (one per skeleton the pose hook keeps)
void rt_log(const char *fmt, ...) { logs++, kept_logs += strstr(fmt, "skeleton kept") != NULL; }
const char *cfg_get(const char *name) { return getenv(name); }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
static int ui_page_gone;   // the page of the UI object's state word is given back (the creator closed)
// runtime/creator_ui.c hands each update to runtime/avatar_beard.c too (tests/avatar_beard_check.c covers it).
void avatar_beard_tick(uint64_t ui) { (void)ui; }

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define A(p) ((uint64_t)(uintptr_t)(p))
static _Alignas(16) uint8_t ui[0x4000];
static _Alignas(16) uint8_t grid[0x900], other_grid[16], cats[0x4b0];

int plat_mem_state(uint64_t addr, uint64_t limit, uint64_t *end) {
    *end = limit;
    // the state word's page, not the object's first: ui is only 16-byte aligned, so the word may lie on the next page
    return ui_page_gone && addr == ((A(ui) + CREATOR_UI_STATE) & ~0xfffull) ? PLAT_MEM_FREE : PLAT_PROT_RW;
}

static void put16(uint8_t *at, uint16_t v) { memcpy(at, &v, 2); }
static void put32(uint8_t *at, uint32_t v) { memcpy(at, &v, 4); }
static void put64(uint8_t *at, uint64_t v) { memcpy(at, &v, 8); }
static uint32_t get32(uint64_t a) { uint32_t v; memcpy(&v, (const void *)(uintptr_t)a, 4); return v; }
static uint16_t get16(uint64_t a) { uint16_t v; memcpy(&v, (const void *)(uintptr_t)a, 2); return v; }
static void set_face(uint32_t face) { put32(ui + CREATOR_UI_FACE, face); }

static int male_row(uint32_t r) { return (r >= 1 && r <= 56) || (r >= 134 && r <= 136); }
static int female_row(uint32_t r) { return (r >= 57 && r <= 113) || r == 133 || (r >= 137 && r <= 141); }

// The AvtChrID reader's hook for one row: the answer it leaves in x0, or -1 when the reader runs on.
static int64_t avt(uint32_t row) {
    uint32_t handle = row;
    Cpu c;
    memset(&c, 0, sizeof c);
    c.x[0] = A(&handle);
    return avatar_hair_avt(&c) ? (int64_t)c.x[0] : -1;
}

// The set-cursor's hook for one call: the scroll flag it leaves; *item gets the item it leaves.
static uint32_t setcursor_at(void *g, uint32_t item_in, uint32_t flag, uint32_t *item) {
    Cpu c;
    memset(&c, 0, sizeof c);
    c.x[0] = A(g);
    c.x[1] = item_in;
    c.x[2] = flag;
    avatar_hair_setcursor(&c);
    if (item) *item = (uint32_t)c.x[1];
    return (uint32_t)c.x[2];
}
static uint32_t setcursor(void *g, uint32_t flag) { return setcursor_at(g, 40, flag, NULL); }

// ---- the grid: the game builds one 12-byte item per listed row, in row order, flags = the gender word
static uint8_t items[160 * 12];
static uint32_t n_items;
static void build_items(uint32_t gender_word) {
    n_items = 0;
    for (uint32_t r = 1; r <= 141; r++) {
        if (!male_row(r) && !female_row(r)) continue;
        uint8_t *it = items + 12 * n_items++;
        memset(it, 0, 12);
        put16(it, 5);
        put32(it + 4, r);
        put16(it + 8, (uint16_t)gender_word);
    }
    put64(grid + 0x850, A(items));
    put64(grid + 0x858, A(items + 12 * n_items));
}
static uint32_t item_row(uint32_t i) { return get32(A(items) + 12 * i + 4); }
static uint32_t item_flags(uint32_t i) { return get16(A(items) + 12 * i + 8); }
static uint32_t row_order_pos(uint32_t row) {   // the record loader's position: among the listed rows, in row order
    uint32_t p = 0;
    for (uint32_t r = 1; r < row; r++) p += male_row(r) || female_row(r);
    return p;
}

static void check_grid(uint32_t face) {
    int fem = face >= 7;
    put32(ui + CREATOR_UI_GENDER, (uint32_t)fem);
    build_items((uint32_t)fem);
    uint32_t worn = fem ? 100 : 30, other = fem ? 40 : 133;
    put32(ui + CREATOR_UI_POSITION, row_order_pos(worn));
    avatar_hair_loaded();
    uint32_t pos = (uint32_t)avatar_hair_items(A(ui), row_order_pos(worn));
    uint32_t own_n = fem ? 63 : 59;
    CHECK(n_items == 122, "face %u: %u items", face, n_items);
    for (uint32_t i = 0; i < n_items; i++) {
        uint32_t r = item_row(i);
        int own = fem ? female_row(r) : male_row(r);
        CHECK(own == (i < own_n), "face %u: item %u (row %u) out of the gender order", face, i, r);
        if (i + 1 < n_items && (i + 1 != own_n)) CHECK(item_row(i + 1) > r, "face %u: items %u and %u not in row order", face, i, i + 1);
        CHECK(item_flags(i) == (own ? (uint32_t)fem : (uint32_t)!fem), "face %u: item %u (row %u) flags %u", face, i, r, item_flags(i));
    }
    CHECK(item_row(pos) == worn, "face %u: the loader's worn row %u is at item %u (row %u)", face, worn, pos, item_row(pos));
    CHECK(get32(A(ui) + CREATOR_UI_POSITION) == pos, "face %u: the position word is not the grid's", face);

    // a pick stores the grid's position; the next build finds the picked row from it
    uint32_t pick_at = 0;
    while (item_row(pick_at) != other) pick_at++;
    put32(ui + CREATOR_UI_POSITION, pick_at);
    avatar_hair_picked(A(ui), other);
    build_items((uint32_t)fem);
    pos = (uint32_t)avatar_hair_items(A(ui), pick_at);
    CHECK(item_row(pos) == other, "face %u: picked row %u came back at item %u (row %u)", face, other, pos, item_row(pos));

    // after a loader run the word counts in row order again
    put32(ui + CREATOR_UI_POSITION, row_order_pos(worn));
    avatar_hair_loaded();
    build_items((uint32_t)fem);
    pos = (uint32_t)avatar_hair_items(A(ui), row_order_pos(worn));
    CHECK(item_row(pos) == worn, "face %u: after a loader run row %u came back at item %u (row %u)", face, worn, pos, item_row(pos));

    // a pick, then the record loader's run (an apply writes the word in row order) and a reopened grid whose items are
    // still in the grid's order: the word is put back in the grid's order
    avatar_hair_picked(A(ui), other);
    put32(ui + CREATOR_UI_POSITION, row_order_pos(other));
    avatar_hair_loaded();
    for (uint32_t i = 0; i < n_items; i++) put16(items + 12 * i + 8, 0x7f);
    pos = (uint32_t)avatar_hair_items(A(ui), row_order_pos(other));
    CHECK(item_row(pos) == other && get32(A(ui) + CREATOR_UI_POSITION) == pos, "face %u: reopened grid: row %u at item %u (row %u)", face, other, pos, item_row(pos));
    CHECK(item_row(0) == (fem ? 57u : 1u) && item_flags(0) == (uint32_t)fem && item_flags(n_items - 1) == (uint32_t)!fem, "face %u: reopened grid: order or flags changed", face);

    // the same without the item loop: the reopened grid's set-cursor gets the loader's word
    avatar_hair_picked(A(ui), other);
    put32(ui + CREATOR_UI_POSITION, row_order_pos(other));
    avatar_hair_loaded();
    uint32_t item;
    setcursor_at(grid, row_order_pos(other), 0, &item);
    CHECK(item_row(item) == other && get32(A(ui) + CREATOR_UI_POSITION) == item, "face %u: set-cursor after a loader run: row %u at item %u (row %u)", face, other, item, item_row(item));
    setcursor_at(grid, 3, 0, &item);
    CHECK(item == 3, "face %u: a cursor move was changed to item %u", face, item);

    // items in neither order, or not the full list, are left alone
    build_items((uint32_t)fem);
    put32(items + 4, 2), put32(items + 16, 1);
    CHECK(avatar_hair_items(A(ui), 7) == 7 && item_row(0) == 2, "face %u: a shuffled grid was changed", face);
    build_items((uint32_t)fem);
    put64(grid + 0x858, A(items + 12 * (n_items - 1)));
    CHECK(avatar_hair_items(A(ui), 7) == 7 && item_row(0) == 1, "face %u: a short grid was changed", face);
}

// ---- the category list: 36-byte items, the Style row (kind 6) shows the worn hairstyle (icon kind 5)
static void check_cats(uint32_t face) {
    int fem = face >= 7;
    put32(ui + CREATOR_UI_GENDER, (uint32_t)fem);
    static const struct { uint16_t kind, icon; uint32_t row; } rows[] = {{6, 5, 30}, {7, 0, 100}, {10, 5, 100}, {6, 5, 100}, {6, 5, 120}};
    uint8_t *it = cats + 0x10;
    put64(cats + 0x498, A(it));
    put64(cats + 0x4a0, A(it + 36 * 5));
    for (int i = 0; i < 5; i++) {
        memset(it + 36 * i, 0, 36);
        put32(it + 36 * i + 4, rows[i].row);
        put16(it + 36 * i + 0xa, rows[i].kind);
        put16(it + 36 * i + 0xc, rows[i].icon);
        it[36 * i + 0xe] = (uint8_t)fem;
    }
    avatar_hair_cats(A(ui));
    uint8_t want[5] = {(uint8_t)fem, (uint8_t)fem, (uint8_t)fem, (uint8_t)fem, (uint8_t)fem};
    want[fem ? 0 : 3] = (uint8_t)!fem;   // the Style row of the other gender's hairstyle
    for (int i = 0; i < 5; i++) CHECK(it[36 * i + 0xe] == want[i], "face %u: category item %d flags %u", face, i, it[36 * i + 0xe]);
    // An end pointer far past the list is not a category list: nothing is read or written, so the items keep their flags
    // and an item-shaped Style row right after the list stays as it is.
    for (int i = 0; i < 5; i++) it[36 * i + 0xe] = (uint8_t)fem;
    uint8_t *past = it + 36 * 5;
    memset(past, 0, 36);
    put32(past + 4, fem ? 30 : 100), put16(past + 0xa, 6), put16(past + 0xc, 5), past[0xe] = 0x5a;
    uint8_t before[0x498];
    memcpy(before, cats, sizeof before);
    put64(cats + 0x4a0, A(it) + 36u * 100000u);
    avatar_hair_cats(A(ui));
    CHECK(!memcmp(before, cats, sizeof before), "face %u: a list past the cap was written to", face);
}

// ---- the fit: two skeletons and hair models made of translations only
#define RIG_BONES 120
typedef struct { const char *name; int parent; double x, y, z; } BoneDef;   // world positions
enum { HEAD = 1, FRONT, SIDE, TAIL };
static const double head_y[2] = {1.608, 1.643};
static BoneDef bones(int g, int i) {
    double h = head_y[g], up = g ? 0.0 : 0.05;   // the hair bones sit higher on the male skeleton
    switch (i) {
    case 0: return (BoneDef){"JU_root", -1, 0, 0, 0};
    case HEAD: return (BoneDef){"JU_head", 0, 0, h, 0};
    case FRONT: return (BoneDef){"DJ_hairF01", HEAD, 0, h + 0.10 + up, 0.08};
    case SIDE: return (BoneDef){"DJ_hairSL01", HEAD, 0.07, h + 0.06 + up, 0};
    default: return (BoneDef){NULL, 0, 0, 0.01 * i, 0};
    }
}
static uint8_t *make_rig_head(int g, double head) {
    uint8_t *r = calloc(1, 0x10000);
    uint32_t parents = 0x100, names = 0x400, locals = 0x1000, strings = 0x4000;
    put16(r, 0x4342);
    put32(r + 0x50, parents), put32(r + 0x58, RIG_BONES), put32(r + 0x60, names), put32(r + 0x70, locals);
    for (int i = 0; i < RIG_BONES; i++) {
        BoneDef b = bones(g, i), p = b.parent >= 0 ? bones(g, b.parent) : (BoneDef){0, 0, 0, 0, 0};
        put16(r + parents + 2 * i, (uint16_t)(int16_t)b.parent);
        put32(r + names + 16 * i, strings);
        if (b.name) strcpy((char *)r + strings, b.name);
        else snprintf((char *)r + strings, 16, "JU_bone%03d", i);
        strings += 16;
        float l[12] = {(float)(b.x - p.x), (float)(b.y - p.y), (float)(b.z - p.z), 0, 0, 0, 0, 1, 1, 1, 1, 0};
        if (i == HEAD) l[1] = (float)head;
        memcpy(r + locals + 48 * i, l, sizeof l);
    }
    return r;
}
static uint8_t *make_rig(int g) { return make_rig_head(g, head_y[g]); }

// A skin of a model whose bones are the listed bones of gender g's skeleton (plus one bone no skeleton has), each bound
// with the inverse of its world position there. A head model lists FC_face too.
static uint8_t *make_skin(int g, int head_model, uint8_t **table) {
    static const int list[] = {HEAD, FRONT, SIDE};
    uint8_t *tbl = calloc(1, 0x2000), *skin = calloc(1, 0x200);
    uint32_t strings = 0x1000;
    int k = 0;
    for (; k < 3 + 1 + head_model; k++) {
        uint8_t *el = tbl + 0xb8 * k;
        BoneDef b = k < 3 ? bones(g, list[k]) : k == 3 ? (BoneDef){"DJ_hairT99", HEAD, 0, head_y[g] - 0.2, -0.1} : (BoneDef){"FC_face", HEAD, 0, head_y[g], 0.1};
        put32(el, strings);
        strcpy((char *)tbl + strings, b.name);
        strings += 16;
        float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, (float)-b.x, (float)-b.y, (float)-b.z, 1};
        memcpy(el + 0x38, m, sizeof m);
    }
    put64(skin + 0x130, A(tbl));
    *table = tbl;
    return skin;
}
static uint64_t elem(uint8_t *tbl, int k) { return A(tbl + 0xb8 * k); }

// The palette builder's hook on one bone: the matrix it leaves (from the element's own).
static void ibind(uint8_t *skin, uint64_t el, float out[16]) {
    Cpu c;
    memset(&c, 0, sizeof c);
    float m[16];
    memcpy(m, (const void *)(uintptr_t)(el + 0x38), sizeof m);
    memcpy(&c.v[2], m, 16), memcpy(&c.v[3], m + 4, 16), memcpy(&c.v[4], m + 8, 16), memcpy(&c.v[6], m + 12, 16);
    avatar_hair_ibind(&c, A(skin), el);
    memcpy(out, &c.v[2], 16), memcpy(out + 4, &c.v[3], 16), memcpy(out + 8, &c.v[4], 16), memcpy(out + 12, &c.v[6], 16);
}
static int unchanged(uint8_t *skin, uint64_t el) {
    float m[16];
    ibind(skin, el, m);
    return !memcmp(m, (const void *)(uintptr_t)(el + 0x38), sizeof m);
}
// diag(s) with translation t, within a tenth of a millimetre
static int is_scale_shift(const float m[16], double s, double tx, double ty, double tz) {
    double want[16] = {s, 0, 0, 0, 0, s, 0, 0, 0, 0, s, 0, tx, ty, tz, 1};
    for (int i = 0; i < 16; i++) if (fabs(m[i] - want[i]) > 1e-4) return 0;
    return 1;
}

static void pose(uint8_t *rig) {
    static _Alignas(16) uint8_t chr[0x308], skin[0x48], data[4];
    uint64_t sp = A(skin);
    put32(data, 0x4d584d44);
    put64(skin + 0x40, A(data));
    put64(chr + 0x300, A(rig));
    avatar_hair_pose(A(&sp), A(chr));
}

// The hairstyle on show: the grid's cursor on row while the grid has the focus.
static void show(uint32_t face, uint32_t row) {
    set_face(face);
    put32(ui + CREATOR_UI_GENDER, face >= 7);
    build_items(face >= 7);
    avatar_hair_loaded();
    avatar_hair_items(A(ui), 0);
    put16(ui + CREATOR_UI_TAB, CREATOR_TAB_HAIR), put32(ui + CREATOR_UI_CATEGORY, 0), put32(ui + CREATOR_UI_FOCUS, 1);
    uint32_t i = 0;
    while (item_row(i) != row) i++;
    put32(grid + 0xc, i);
    Cpu c;
    memset(&c, 0, sizeof c);
    c.x[0] = A(ui);
    creator_ui_tick(&c);
    avatar_hair_tick(A(ui));
}

static void check_fit(void) {
    uint8_t *rig[2] = {make_rig(0), make_rig(1)}, *ftbl, *mtbl, *htbl;
    uint8_t *fhair = make_skin(1, 0, &ftbl), *mhair = make_skin(0, 0, &mtbl), *head = make_skin(1, 1, &htbl);
    pose(rig[0]);
    pose(rig[1]);
    CHECK(kept_logs == 2, "%d skeletons kept, not the male and the female one", kept_logs);
    // a skeleton whose head joint height is NaN is no gender's body
    uint8_t *nan_rig = make_rig_head(0, NAN);
    pose(nan_rig);
    CHECK(kept_logs == 2, "a skeleton with a NaN head height was kept");

    // a male face with its own hairstyle on show: nothing to fit, every bone keeps its bind
    show(0, 30);
    for (int k = 0; k < 4; k++) CHECK(unchanged(fhair, elem(ftbl, k)), "male face, own hair on show: female hair bone %d changed", k);

    // a female hairstyle on the male face: a female hair's bones take the male skeleton's binds
    show(0, 100);
    float m[16];
    double hm = head_y[0], hf = head_y[1];
    ibind(fhair, elem(ftbl, 1), m);   // the front bone: the male bind, no tune
    CHECK(is_scale_shift(m, 1, 0, -(hm + 0.15), -0.08), "front bone: %f %f %f", m[12], m[13], m[14]);
    ibind(fhair, elem(ftbl, 2), m);   // a side lock: the male bind, 5 mm up and 4.3 cm back
    CHECK(is_scale_shift(m, 1, -0.07, -(hm + 0.11) + 0.005, -0.043), "side bone: %f %f %f", m[12], m[13], m[14]);
    ibind(fhair, elem(ftbl, 0), m);   // the scalp cap: x1.06 about the head joint, 2.8 cm back
    CHECK(is_scale_shift(m, 1.06, 0, -1.06 * hm, -0.028), "cap bone: %f %f %f %f", m[0], m[12], m[13], m[14]);
    ibind(fhair, elem(ftbl, 3), m);   // a bone no skeleton has: moves with the head joint
    CHECK(is_scale_shift(m, 1, 0, -(hf - 0.2) + hf - hm, 0.1), "tail bone: %f %f %f", m[12], m[13], m[14]);
    CHECK(unchanged(head, elem(htbl, 1)), "a head model's bone changed");
    CHECK(unchanged(mhair, elem(mtbl, 1)), "a male hair on the male face changed");

    // back to a male hairstyle on the same face: a male hair is left alone, the female hair (by its shape) is still fitted
    show(0, 30);
    CHECK(unchanged(mhair, elem(mtbl, 0)) && unchanged(mhair, elem(mtbl, 2)), "a male hair changed after the female one");
    CHECK(!unchanged(fhair, elem(ftbl, 1)), "the female hair lost its fit when its row left the screen");
    // another model loaded at the same addresses: a male hair's table in the female hair's place is judged afresh (its cap
    // keeps its own bind), not by the female hair's facts
    uint8_t saved[0x2000];
    memcpy(saved, ftbl, sizeof saved);
    CHECK(!unchanged(fhair, elem(ftbl, 0)), "the female hair's cap not fitted");
    memcpy(ftbl, mtbl, sizeof saved);
    CHECK(unchanged(fhair, elem(ftbl, 0)), "a male hair at the female hair's addresses took its fit");
    memcpy(ftbl, saved, sizeof saved);

    // a male hairstyle with a table entry on a female face: the female binds, then x1.12 about the middle of the skull,
    // 1.2 cm down and 4 mm forward (row 33)
    show(9, 33);
    ibind(mhair, elem(mtbl, 1), m);
    double hc = hf + 0.10;
    CHECK(is_scale_shift(m, 1.12, 0, -1.12 * hc + hc - 0.012 - (hf + 0.10), 0.004 - 0.08), "row 33 front bone: %f %f %f %f", m[0], m[12], m[13], m[14]);
    // one without an entry: the female binds only (row 40)
    show(9, 40);
    ibind(mhair, elem(mtbl, 1), m);
    CHECK(is_scale_shift(m, 1, 0, -(hf + 0.10), -0.08), "row 40 front bone: %f %f %f", m[12], m[13], m[14]);

    // a face change forgets that a hairstyle of the other gender was on show
    show(12, 100);
    CHECK(unchanged(mhair, elem(mtbl, 1)), "a new face kept the other gender's fit before one was on show");

    // the creator gone: nothing is fitted
    show(3, 100);
    CHECK(!unchanged(fhair, elem(ftbl, 1)), "female hair on face 3 not fitted");
    put32(ui + CREATOR_UI_STATE, CREATOR_UI_QUESTION);
    ticks += CREATOR_UI_LIVE_TICKS;
    CHECK(!unchanged(fhair, elem(ftbl, 1)), "question on screen: the female hair lost its fit");
    put32(ui + CREATOR_UI_STATE, 0);
    ticks += 1;
    CHECK(unchanged(fhair, elem(ftbl, 1)), "the creator gone: the female hair is still fitted");

    // with both skeletons kept and the creator closed, the pose hook does nothing: a changed male body is not read
    uint8_t *taller = make_rig_head(0, head_y[0] + 0.005);
    pose(taller);
    CHECK(kept_logs == 2, "the creator closed: the pose hook read a skeleton");
    // the close cleared the other gender's mark: a creator opened again on the same face with its own hairstyle on show
    // fits nothing, and the same other-gender hairstyle as before is fitted again
    ticks += 1;
    creator_ui_seen(A(ui));
    show(3, 30);
    CHECK(unchanged(fhair, elem(ftbl, 1)), "reopened creator, own hairstyle: the female hair is fitted");
    show(3, 100);
    CHECK(!unchanged(fhair, elem(ftbl, 1)), "reopened creator: the female hair is not fitted");
    ticks += CREATOR_UI_LIVE_TICKS;
    CHECK(unchanged(fhair, elem(ftbl, 1)), "closed again: the female hair is still fitted");
    ticks += 1;
    creator_ui_seen(A(ui));
    show(3, 100);
    CHECK(!unchanged(fhair, elem(ftbl, 1)), "reopened on the same face and hairstyle: the female hair is not fitted");
    // while the creator is up the pose hook reads again
    pose(taller);
    CHECK(kept_logs == 3, "creator up: the changed male body was not kept");
    // closed with no bind hook call in between: the pose hook clears the mark, so a creator opened again on the same face
    // with its own hairstyle on show fits nothing
    ticks += CREATOR_UI_LIVE_TICKS;
    pose(taller);
    ticks += 1;
    creator_ui_seen(A(ui));
    show(3, 30);
    CHECK(unchanged(fhair, elem(ftbl, 1)), "closed, then only posed: the reopened creator fits the female hair");
    void *bufs[] = {rig[0], rig[1], nan_rig, taller, ftbl, mtbl, htbl, fhair, mhair, head};
    for (size_t i = 0; i < sizeof bufs / sizeof *bufs; i++) free(bufs[i]);
}

int main(int argc, char **argv) {
    put64(ui + CREATOR_UI_GRID, A(grid));
    put64(ui + CREATOR_UI_CATS, A(cats));
    if (argc > 1 && !strcmp(argv[1], "off")) {   // XCX_HAIR_FIT=0
        ticks = 1000;
        creator_ui_seen(A(ui));
        uint8_t *rig = make_rig(0), *tbl, *hair = make_skin(1, 0, &tbl);
        pose(rig);
        show(0, 100);
        for (int k = 0; k < 4; k++) CHECK(unchanged(hair, elem(tbl, k)), "fit off: bone %d changed", k);
        free(rig), free(tbl), free(hair);
        printf("%s: %d failures\n", failures ? "FAIL" : "ok", failures);
        return failures != 0;
    }
    static const uint32_t male[] = {1, 30, 56, 134, 135, 136};
    static const uint32_t female[] = {57, 100, 113, 133, 137, 141};
    static const uint32_t story[] = {114, 123, 132};
    static const uint32_t outside[] = {0, 142, 0xffff};
    static const uint32_t faces[] = {0, 3, 6, 7, 10, 13};

    // before the creator is seen nothing is answered
    set_face(0);
    CHECK(avt(1) == -1, "no creator yet: row 1 answered");
    CHECK(setcursor(grid, 0) == 0, "no creator yet: the scroll flag changed");

    // the record loader's entry makes the creator live before its first update
    ticks = 1000;
    creator_ui_seen(A(ui));
    CHECK(creator_ui() == A(ui), "the loader's UI is not the creator's");

    for (size_t f = 0; f < sizeof faces / sizeof *faces; f++) {
        set_face(faces[f]);
        for (size_t i = 0; i < sizeof male / sizeof *male; i++)
            CHECK(avt(male[i]) == faces[f], "face %u: male row %u not listed", faces[f], male[i]);
        for (size_t i = 0; i < sizeof female / sizeof *female; i++)
            CHECK(avt(female[i]) == faces[f], "face %u: female row %u not listed", faces[f], female[i]);
        for (size_t i = 0; i < sizeof story / sizeof *story; i++)
            CHECK(avt(story[i]) == -1, "face %u: story row %u listed", faces[f], story[i]);
        for (size_t i = 0; i < sizeof outside / sizeof *outside; i++)
            CHECK(avt(outside[i]) == -1, "face %u: row %u outside the table listed", faces[f], outside[i]);
        check_grid(faces[f]);
        check_cats(faces[f]);
    }
    static const uint32_t no_face[] = {14, 32, 0xffffffffu};
    for (size_t i = 0; i < sizeof no_face / sizeof *no_face; i++) {
        set_face(no_face[i]);
        CHECK(avt(1) == -1 && avt(57) == -1, "face word %u answered", no_face[i]);
        build_items(0);
        CHECK(avatar_hair_items(A(ui), 5) == 5 && item_row(0) == 1, "face word %u: the grid was changed", no_face[i]);
    }

    // the scroll flag: raised for the Hair grid only, and only from 0
    CHECK(setcursor(grid, 0) == 1, "hair grid: flag 0 not raised");
    CHECK(setcursor(grid, 1) == 1, "hair grid: flag 1 changed");
    CHECK(setcursor(other_grid, 0) == 0, "another grid: flag raised");
    CHECK(setcursor(NULL, 0) == 0, "no grid: flag raised");

    // the update keeps the creator live; without it for CREATOR_UI_LIVE_TICKS the hooks leave everything alone
    Cpu c;
    memset(&c, 0, sizeof c);
    c.x[0] = A(ui);
    ticks += CREATOR_UI_LIVE_TICKS - 1;
    creator_ui_tick(&c);
    ticks += CREATOR_UI_LIVE_TICKS - 1;
    set_face(2);
    CHECK(avt(56) == 2, "just inside the window after the update: row 56 not listed");
    ticks += 1;
    CHECK(creator_ui() == 0, "a full window after the update the creator is still up");
    CHECK(avt(56) == -1, "creator gone: row 56 answered");
    CHECK(setcursor(grid, 0) == 0, "creator gone: the scroll flag changed");
    creator_ui_seen(0);
    CHECK(creator_ui() == 0, "a null UI made the creator live");

    // up, then down, then asked again: the object was dropped, so even a clock back inside the window reads nothing,
    // and a creator opened again at the same address is noted as a new one
    ticks -= 1;
    CHECK(creator_ui() == 0, "the closed creator's UI object was kept");
    CHECK(avt(56) == -1, "closed creator: row 56 answered");
    CHECK(setcursor(grid, 0) == 0, "closed creator: the scroll flag changed");
    int logged = logs;
    creator_ui_seen((uint64_t)(uintptr_t)ui);
    CHECK(creator_ui() == (uint64_t)(uintptr_t)ui, "the reopened creator is not up");
    CHECK(logs == logged + 1, "the reopened creator's UI object was not logged as new");

    // the update stops while the "Discard current edits" question is on screen: the creator stays up as long as the state
    // word says so, its page is there, and CREATOR_UI_QUESTION_TICKS have not passed
    put32(ui + CREATOR_UI_STATE, CREATOR_UI_QUESTION);
    ticks += CREATOR_UI_LIVE_TICKS;
    CHECK(creator_ui() == A(ui) && avt(56) == 2, "question on screen: the creator is not up");
    ui_page_gone = 1;
    ticks += 1;
    CHECK(creator_ui() == 0, "the UI object's page gone: the creator is still up");
    ui_page_gone = 0;
    CHECK(creator_ui() == 0, "the page came back after the creator was found gone: the creator is up again");
    creator_ui_seen(A(ui));
    ticks += CREATOR_UI_QUESTION_TICKS;
    CHECK(creator_ui() == 0, "question word left for longer than CREATOR_UI_QUESTION_TICKS: the creator is still up");
    put32(ui + CREATOR_UI_STATE, 0);

    ticks += 100;
    creator_ui_seen(A(ui));
    check_fit();

    printf("%s: %d failures\n", failures ? "FAIL" : "ok", failures);
    return failures != 0;
}
