// Every hairstyle of both genders in the character creator's Hair list, on every face, and the fit of a hair cut for the
// other gender (avatar_hair.h; docs/character-creator.md).
//
// The creator lists the rows of ITM_AvatarHairList whose AvtChrID equals the base face it edits (the UI's face word).
// Every reader that builds or searches that list compares the AvtChrID with that word, so answering it for a row puts the
// row on the face's list everywhere at once: the grid's items, the cursor's start position, the pick and the stored
// choice. The game keeps the choice as the hairstyle's ResourceID, so it stays when the creator closes.
#include "avatar_hair.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "cfg.h"
#include "creator_ui.h"
#include "host.h"
#include "platform/platform.h"

#define MALE_FACES 7   // base faces 0 to 6 are male, 7 to 13 female (MNU_AvatarCharList)
#define FACES 14
#define TABLE_ROWS 141 // ITM_AvatarHairList's rows are 1 to 141

// The creator's rows by the gender they are cut for (docs/character-creator.md, "Hairstyles per face"). Rows 114 to 132
// are the story characters' (AvtChrID 14 to 32) and are on no list.
typedef struct { uint16_t first, last; } RowRun;
static const RowRun male_rows[] = {{1, 56}, {134, 136}};
static const RowRun female_rows[] = {{57, 113}, {133, 133}, {137, 141}};

static int in_runs(const RowRun *runs, size_t n, uint32_t row) {
    for (size_t i = 0; i < n; i++)
        if (row >= runs[i].first && row <= runs[i].last) return 1;
    return 0;
}

// 0 for a male creator row, 1 for a female one, -1 for any other row.
static int row_gender(uint32_t row) {
    if (in_runs(male_rows, sizeof male_rows / sizeof *male_rows, row)) return 0;
    if (in_runs(female_rows, sizeof female_rows / sizeof *female_rows, row)) return 1;
    return -1;
}

static int face_gender(uint32_t face) { return face >= MALE_FACES; }

int avatar_hair_listed(uint32_t face, uint32_t row) { return face < FACES && row_gender(row) >= 0; }

int avatar_hair_avt(Cpu *c) {
    uint64_t ui = creator_ui();
    if (!ui) return 0;
    uint32_t face = LD32(ui + CREATOR_UI_FACE);
    if (!avatar_hair_listed(face, LD32(c->x[0]))) return 0;
    static uint32_t logged = ~0u;
    if (logged != face) {
        logged = face;
        rt_log("avatar hair: face %u lists every creator hairstyle", face);
    }
    c->x[0] = face;
    return 1;
}

// ---- the grid's order and the worn hairstyle
//
// The grid (UI + CREATOR_UI_GRID) has its own item array, built by the game in row order. avatar_hair_items puts the
// wearer's gender first and gives each item of the other gender that gender's flags word, so the cell pane draws it from
// the other gender's icon sheet: both halves show the game's own icons.
#define GRID_CURSOR 0xc   // u32: the grid's cursor, an index into its items
#define GRID_ITEMS 0x850  // u64: the first item, then (+8) the end of the items
#define ITEM_BYTES 12     // an item: u16 kind, u32 row at +4, u16 flags at +8 (the gender word: which icon sheet)

// The creator's rows in row order (as the game builds the grid and the record loader counts): their number.
static uint32_t rows_in_row_order(uint32_t out[TABLE_ROWS]) {
    uint32_t n = 0;
    for (uint32_t r = 1; r <= TABLE_ROWS; r++)
        if (row_gender(r) >= 0) out[n++] = r;
    return n;
}

// The same rows in the grid's order for a wearer of gender g: g's rows, then the other gender's, each in row order.
static void rows_in_grid_order(int g, uint32_t out[TABLE_ROWS]) {
    uint32_t n = 0;
    for (int other = 0; other < 2; other++)
        for (uint32_t r = 1; r <= TABLE_ROWS; r++)
            if (row_gender(r) == (other ? !g : g)) out[n++] = r;
}

// The worn hairstyle is kept as a row: the UI's position word counts in row order when the record loader wrote it and in
// the grid's order when the pick handler or avatar_hair_items did. The loader, the item loop and the pick handler run on
// the game's thread, as does avatar_hair_tick, the only other reader.
static uint32_t worn_row, worn_face;
static int worn_known;   // worn_row holds for worn_face; every record loader run clears it

void avatar_hair_loaded(void) { worn_known = 0; }

static uint32_t worn(uint64_t ui, uint32_t face) {
    if (worn_known && worn_face == face) return worn_row;
    static uint32_t rows[TABLE_ROWS], n;   // the creator rows in row order, built on the first call (the game's thread)
    if (!n) n = rows_in_row_order(rows);
    uint32_t pos = LD32(ui + CREATOR_UI_POSITION);
    return pos < n ? rows[pos] : 0;
}

// The worn hairstyle's place among the rows in the grid's order (order, n rows), stored as the position word; UINT32_MAX
// when it is not among them.
static uint32_t place_worn(uint64_t ui, uint32_t face, const uint32_t *order, uint32_t n) {
    uint32_t target = worn(ui, face);
    for (uint32_t i = 0; i < n; i++)
        if (order[i] == target) {
            worn_row = target, worn_face = face, worn_known = 1;
            ST32(ui + CREATOR_UI_POSITION, i);
            return i;
        }
    return UINT32_MAX;
}

uint64_t avatar_hair_items(uint64_t ui, uint64_t pos) {
    uint32_t face = LD32(ui + CREATOR_UI_FACE);
    uint64_t grid = LD64(ui + CREATOR_UI_GRID);
    if (face >= FACES || !grid) return pos;
    uint64_t b = LD64(grid + GRID_ITEMS), e = LD64(grid + GRID_ITEMS + 8);
    uint32_t natural[TABLE_ROWS], order[TABLE_ROWS], n = rows_in_row_order(natural);
    if (e < b || e - b != (uint64_t)n * ITEM_BYTES) return pos;   // not the full hairstyle list
    int g = face_gender(face), in_row_order = 1, in_grid_order = 1;
    rows_in_grid_order(g, order);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t r = LD32(b + ITEM_BYTES * (uint64_t)i + 4);
        in_row_order &= r == natural[i];
        in_grid_order &= r == order[i];
    }
    // The game builds the items in row order; reopening the grid can hand over the items already put in order here.
    if (!in_row_order && !in_grid_order) return pos;   // some other arrangement: left as it is
    if (in_row_order) {
        uint32_t item[TABLE_ROWS][3], at[TABLE_ROWS + 1];
        for (uint32_t i = 0; i < n; i++) {
            at[natural[i]] = i;
            for (int q = 0; q < 3; q++) item[i][q] = LD32(b + ITEM_BYTES * (uint64_t)i + 4u * q);
        }
        for (uint32_t i = 0; i < n; i++)
            for (int q = 0; q < 3; q++) ST32(b + ITEM_BYTES * (uint64_t)i + 4u * q, item[at[order[i]]][q]);
    }
    uint32_t wf = LD32(ui + CREATOR_UI_GENDER);
    for (uint32_t i = 0; i < n; i++) ST16(b + ITEM_BYTES * (uint64_t)i + 8, row_gender(order[i]) == g ? wf : wf ^ 1u);
    uint32_t at = place_worn(ui, face, order, n);
    return at == UINT32_MAX ? pos : at;
}

void avatar_hair_setcursor(Cpu *c) {
    uint64_t ui = creator_ui();
    if (!ui || !c->x[0] || c->x[0] != LD64(ui + CREATOR_UI_GRID)) return;
    if ((uint32_t)c->x[2] == 0) c->x[2] = 1;
    // Reopening the grid without building its items again hands over the position word as it stands. After a record
    // loader run it counts in row order, while the items are still in the grid's order.
    uint32_t face = LD32(ui + CREATOR_UI_FACE);
    if (worn_known || face >= FACES || (uint32_t)c->x[1] != LD32(ui + CREATOR_UI_POSITION)) return;
    uint64_t b = LD64(c->x[0] + GRID_ITEMS), e = LD64(c->x[0] + GRID_ITEMS + 8);
    uint32_t order[TABLE_ROWS], natural[TABLE_ROWS], n = rows_in_row_order(natural);
    if (e < b || e - b != (uint64_t)n * ITEM_BYTES) return;
    rows_in_grid_order(face_gender(face), order);
    for (uint32_t i = 0; i < n; i++)
        if (LD32(b + ITEM_BYTES * (uint64_t)i + 4) != order[i]) return;
    uint32_t at = place_worn(ui, face, order, n);
    if (at != UINT32_MAX) c->x[1] = at;
}

void avatar_hair_picked(uint64_t ui, uint32_t row) {
    worn_row = row, worn_face = LD32(ui + CREATOR_UI_FACE), worn_known = 1;
}

// The hair tab's category list (UI + CREATOR_UI_CATS) is a widget over 36-byte items. The Style row shows the worn
// hairstyle's icon from an item of its own: kind 6 at +0xa, the row at +4, icon kind 5 (a hair icon) at +0xc, the gender
// flags byte at +0xe.
#define CAT_ITEMS 0x498   // u64: the first item, then (+8) the end
#define CAT_BYTES 36
#define CAT_KIND_STYLE 6
#define CAT_ICON_HAIR 5
// The hair tab lists at most seven categories (Style, Special, the three colours, Mustache and Beard). A list longer than
// this is not that list (a bad end pointer) and is left alone, so the hook writes nothing past a real list's end.
#define CAT_MAX_ITEMS 16

void avatar_hair_cats(uint64_t ui) {
    uint32_t face = LD32(ui + CREATOR_UI_FACE);
    uint64_t w = LD64(ui + CREATOR_UI_CATS);
    if (face >= FACES || !w) return;
    uint64_t b = LD64(w + CAT_ITEMS), e = LD64(w + CAT_ITEMS + 8);
    if (e < b || (e - b) % CAT_BYTES) return;
    if (e - b > CAT_MAX_ITEMS * CAT_BYTES) return;
    uint32_t wf = LD32(ui + CREATOR_UI_GENDER) & 0xffu;
    for (uint64_t it = b; it < e; it += CAT_BYTES) {
        int rg = row_gender(LD32(it + 4));
        if (LD16(it + 0xa) == CAT_KIND_STYLE && LD16(it + 0xc) == CAT_ICON_HAIR && rg >= 0)
            ST8(it + 0xe, rg == face_gender(face) ? wf : wf ^ 1u);
    }
}

// ---- the fit of a hair cut for the other gender
//
// A hair model keeps one inverse bind matrix per skin bone: the skin's bone table (skin + SKIN_BONES) holds BONE_BYTES
// elements, each the offset of the bone's name from the table, then the matrix at +BONE_BIND (four columns of four floats,
// translation in the last). The game skins the hair as pose(wearer's bone) * inverse bind. The skeletons differ by gender
// (the head joint 3.5 cm, the hair bones about 5 cm), so a hair bound to the other gender's skeleton floats or sinks into
// the head. avatar_hair_ibind gives each bone of such a hair the inverse of the wearer's own bind of the bone with the same
// name (a bone the wearer lacks moves with the head joint), then scales and shifts the hair about the head: fit_tune for a
// female hair on a male head, the table of runtime/avatar_hair_fits.inc for single male hairs on a female head.
#define SKIN_BONES 0x130
#define BONE_BYTES 0xb8
#define BONE_BIND 0x38
#define HAIR_MAX_BONES 80          // the largest bone table scanned; the table ends at a zero or out-of-range name offset
#define BONE_NAME_MAX 0x8000       // a name offset beyond this ends the table too
#define NAME_CHARS 23
#define HEAD_JOINT "JU_head"
#define HAIR_BONE "DJ_hair"        // every strand bone; "DJ_hairS..." are the side locks
#define FACE_BONE "FC_face"        // a head model lists hair bones as well, but also this one
#define HEAD_CENTER_UP 0.10        // the middle of the skull lies about this far above the head joint (metres)
#define FAR_MIN 0.025              // a hair bone this far (up to FAR_MAX) above or below the wearer's is cut for the other gender
#define FAR_MAX 0.2
#define FIT_MIN_CHANGE 2e-3        // a bind closer than this to the wearer's is left as it is (metres, matrix entries)
#define FIT_MAX_CHANGE 0.5         // a change this large is a wrong match and is left alone

typedef struct { double m[4][4]; } M4;
typedef struct { double scale, up, forward; } FitTune;   // a factor and metres, about the wearer's head joint
typedef struct { uint8_t row; double scale, x, y, z, tilt; } HairFit;   // scale as a change (0.07 = x1.07), metres, degrees
#include "avatar_hair_fits.inc"

// A female hair on a male head: the scalp cap's bone (the head joint) a little larger and back, the side locks' bones back,
// since a male head's ear sits further back than a female hair's cutout. A male hair on a female head has no tune.
static const FitTune tune_cap = {1.06, 0.0, -0.028}, tune_side = {1.0, 0.005, -0.043};

static int fit_on(void) {
    static int on = -1;
    if (on < 0) {
        const char *v = cfg_get("XCX_HAIR_FIT");
        on = !v || strcmp(v, "0");
    }
    return on;
}

static float ldf(uint64_t a) { uint32_t v = LD32(a); float f; memcpy(&f, &v, 4); return f; }
static M4 m4_identity(void) { M4 r = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}}; return r; }
static M4 m4_from_floats(const float f[16]) {   // four columns of four floats
    M4 r;
    for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) r.m[i][j] = f[4 * j + i];
    return r;
}
static M4 m4_from_mem(uint64_t a) {
    float f[16];
    for (int k = 0; k < 16; k++) f[k] = ldf(a + 4u * (unsigned)k);
    return m4_from_floats(f);
}
static M4 m4_mul(M4 a, M4 b) {
    M4 r;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            double s = 0;
            for (int k = 0; k < 4; k++) s += a.m[i][k] * b.m[k][j];
            r.m[i][j] = s;
        }
    return r;
}
static M4 m4_inv(M4 a) {   // affine inverse; the identity for a singular matrix
    double (*m)[4] = a.m;
    double c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2], c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    double det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    M4 r = m4_identity();
    if (fabs(det) < 1e-12) return r;
    double d = 1.0 / det;
    r.m[0][0] = c00 * d; r.m[1][0] = c01 * d; r.m[2][0] = c02 * d;
    r.m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * d; r.m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * d; r.m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * d;
    r.m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * d; r.m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * d; r.m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * d;
    for (int i = 0; i < 3; i++) r.m[i][3] = -(r.m[i][0] * m[0][3] + r.m[i][1] * m[1][3] + r.m[i][2] * m[2][3]);
    return r;
}
// Scale s and a tilt (degrees about the left/right axis) about pivot pv, then a shift (dx, dy, dz).
static M4 m4_about(double s, double tilt_deg, const double pv[3], double dx, double dy, double dz) {
    double th = tilt_deg * 3.14159265358979 / 180.0, cs = cos(th), sn = sin(th);
    double R[3][3] = {{1, 0, 0}, {0, cs, -sn}, {0, sn, cs}}, d[3] = {dx, dy, dz};
    M4 t = m4_identity();
    for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) t.m[a][b] = s * R[a][b];
    for (int a = 0; a < 3; a++) t.m[a][3] = pv[a] - (t.m[a][0] * pv[0] + t.m[a][1] * pv[1] + t.m[a][2] * pv[2]) + d[a];
    return t;
}

// A bone name (at most NAME_CHARS characters) and its FNV-1a hash.
static uint32_t read_name(uint64_t at, char out[NAME_CHARS + 1]) {
    uint32_t h = 2166136261u;
    int k = 0;
    for (; k < NAME_CHARS; k++) {
        uint8_t ch = LD8(at + (uint64_t)k);
        if (!ch) break;
        out[k] = (char)ch;
        h = (h ^ ch) * 16777619u;
    }
    out[k] = 0;
    return h;
}
static uint32_t name_hash(const char *s) {
    uint32_t h = 2166136261u;
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    return h;
}

// ---- the wearer's skeleton
//
// A skeleton file starts with "BC" (RIG_MAGIC); +0x50 the offset of its parent table (s16 per bone), +0x58 the bone count,
// +0x60 the offset of its names (16 bytes per bone, the first word the file offset of the name), +0x70 the offset of its
// local transforms (48 bytes per bone: position, quaternion, scale). The creator's bodies are the skeletons of more than
// RIG_MIN_BONES bones whose head joint stands at a gender's height; the male and the female one are kept as copies.
#define RIG_MAGIC 0x4342
#define RIG_MIN_BONES 100
#define RIG_MAX_BONES 400
#define MODEL_MAGIC 0x4d584d44    // "DMXM", the skin's model data (skin + 0x40)
static const double head_height[2][2] = {{1.595, 1.62}, {1.635, 1.655}};   // the head joint's height, male and female (metres)

typedef struct { int n, head; M4 world[RIG_MAX_BONES]; uint32_t name[RIG_MAX_BONES]; } Rig;   // head: the head joint's bone

// The fit's lock: the kept skeletons and the decisions per bone (the pose feed and the palette builder may run on more
// than one thread).
static PlatMutex fit_lock = PLAT_MUTEX_INIT;
static Rig *kept[2];        // the male and the female wearer's skeleton; replaced under fit_lock, read atomically outside it
static uint32_t kept_gen;   // bumped with every change of kept
static int creator_was_up;  // avatar_hair_tick ran since the skeletons were kept
static int fit_closed;      // fit_word was cleared at the creator's close; avatar_hair_tick starts over

// What the fit depends on besides the model, published by avatar_hair_tick (the game's thread) in one word for the palette
// builder's threads: the hairstyle on show (bits 0 to 7), the face (8 to 15), whether a hairstyle of the other gender was on
// show for this face (bit 16), and a generation bumped at every change (32 and up).
static uint64_t fit_word;
#define FIT_ROW(w) ((uint32_t)(w) & 0xffu)
#define FIT_FACE(w) ((uint32_t)((w) >> 8) & 0xffu)
#define FIT_CROSS(w) ((uint32_t)((w) >> 16) & 1u)

// When the creator has closed (creator_ui() reads 0), forgets what it showed: fit_word w goes to 0, so the bind hook returns
// at its first check from then on, and avatar_hair_tick publishes the next creator's hairstyle afresh. A word published
// meanwhile by a reopened creator is kept. 1 when the creator is closed.
static int fit_word_close(uint64_t w) {
    if (creator_ui()) return 0;
    if (w && __atomic_compare_exchange_n(&fit_word, &w, 0, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        __atomic_store_n(&fit_closed, 1, __ATOMIC_RELEASE);
    return 1;
}
#define RIG_SEEN 32
static struct { uint64_t rig; uint32_t print; } rig_seen[RIG_SEEN];   // skeletons already read, by address and fingerprint
static unsigned rig_seen_next;

// Reads the skeleton at rig, of n bones (RIG_MIN_BONES < n <= RIG_MAX_BONES), into r. 0 when it has no head joint.
static int rig_read(uint64_t rig, int n, Rig *r) {
    r->n = n;
    r->head = -1;
    uint32_t parents = LD32(rig + 0x50), names = LD32(rig + 0x60), locals = LD32(rig + 0x70);
    uint8_t done[RIG_MAX_BONES] = {0};
    for (int pass = 0, left = 1; pass < n && left; pass++) {   // parents first, whatever the file's order
        left = 0;
        for (int i = 0; i < n; i++) {
            if (done[i]) continue;
            int p = (int16_t)LD16(rig + parents + 2 * (uint64_t)i);
            if (p >= n || (p >= 0 && !done[p])) { left = 1; continue; }
            uint64_t l = rig + locals + 48 * (uint64_t)i;
            double x = ldf(l + 16), y = ldf(l + 20), z = ldf(l + 24), w = ldf(l + 28), s[3] = {ldf(l + 32), ldf(l + 36), ldf(l + 40)};
            M4 m = {{{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), ldf(l)},
                     {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), ldf(l + 4)},
                     {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y), ldf(l + 8)}, {0, 0, 0, 1}}};
            for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) m.m[a][b] *= s[b];
            r->world[i] = p < 0 ? m : m4_mul(r->world[p], m);
            done[i] = 1;
        }
    }
    uint32_t head = name_hash(HEAD_JOINT);
    for (int i = 0; i < n; i++) {
        char nm[NAME_CHARS + 1];
        r->name[i] = read_name(rig + LD32(rig + names + 16 * (uint64_t)i), nm);
        if (r->name[i] == head) r->head = i;
    }
    return r->head >= 0;
}

// A skeleton file's fingerprint: its bone count and every bone's local height (one load per bone), so a file loaded at the
// address of an earlier one is read again.
static uint32_t rig_print(uint64_t rig, int n) {
    uint32_t h = 2166136261u ^ (uint32_t)n, locals = LD32(rig + 0x70);
    for (int i = 0; i < n; i++) h = (h ^ LD32(rig + locals + 48 * (uint64_t)i + 4)) * 16777619u;
    return h;
}

static int rig_same(const Rig *a, const Rig *b) {
    return a->n == b->n && !memcmp(a->world, b->world, (size_t)a->n * sizeof(M4)) && !memcmp(a->name, b->name, (size_t)a->n * sizeof(uint32_t));
}

// The game poses the creator's bodies on the preset screen, before the creator's UI object exists, and not again while the
// creator is up, so the copies are taken there. Once both are kept and a creator that was up has closed, the hook returns
// at once: the skeleton files do not change. Before that it clears the creator's hairstyle word at the close. Keeping a
// copy changes nothing in the game.
void avatar_hair_pose(uint64_t wrap, uint64_t chr) {
    if (!fit_on()) return;
    uint64_t w = __atomic_load_n(&fit_word, __ATOMIC_ACQUIRE);
    if (w) fit_word_close(w);
    if (__atomic_load_n(&creator_was_up, __ATOMIC_ACQUIRE) && __atomic_load_n(&kept[0], __ATOMIC_ACQUIRE) &&
        __atomic_load_n(&kept[1], __ATOMIC_ACQUIRE) && !creator_ui())
        return;
    uint64_t skin = LD64(wrap), data = skin ? LD64(skin + 0x40) : 0;
    if (!data || LD32(data) != MODEL_MAGIC) return;
    uint64_t sub = LD64(chr + 0x28), cand[3] = {LD64(chr + 0x300), LD64(chr + 0x2f8), sub ? LD64(sub + 8) : 0}, rig = 0;
    for (int k = 0; k < 3 && !rig; k++)
        if (cand[k] && LD16(cand[k]) == RIG_MAGIC) rig = cand[k];
    if (!rig) return;
    // every bone of a skin passes here: a skeleton is read once per tick and thread
    static __thread struct { uint64_t rig, tick; } seen[4];
    uint64_t tick = frame_step_ticks();
    for (int k = 0; k < 4; k++)
        if (seen[k].rig == rig && seen[k].tick == tick) return;
    static __thread unsigned next;
    unsigned slot = next++ % 4;
    seen[slot].rig = rig, seen[slot].tick = tick;
    int n = (int)LD32(rig + 0x58);
    if (n <= RIG_MIN_BONES || n > RIG_MAX_BONES) return;
    uint32_t print = rig_print(rig, n);
    plat_mutex_lock(&fit_lock);
    for (int k = 0; k < RIG_SEEN; k++)
        if (rig_seen[k].rig == rig && rig_seen[k].print == print) {
            plat_mutex_unlock(&fit_lock);
            return;
        }
    rig_seen[rig_seen_next % RIG_SEEN].rig = rig, rig_seen[rig_seen_next % RIG_SEEN].print = print;
    rig_seen_next++;
    plat_mutex_unlock(&fit_lock);
    // The read, the copy and the log run outside the lock; the lock covers only the swap of kept, which the palette
    // builder's threads read under it.
    Rig *r = malloc(sizeof *r);
    if (!r) return;
    double y = 0;
    int g = -1;
    if (rig_read(rig, n, r)) {
        y = r->world[r->head].m[1][3];
        for (int k = 0; k < 2; k++)
            if (y > head_height[k][0] && y < head_height[k][1]) g = k;   // a NaN height is no gender's
    }
    Rig *old = NULL;
    if (g >= 0) {
        plat_mutex_lock(&fit_lock);
        if (kept[g] && rig_same(kept[g], r)) {
            g = -1;
        } else {
            old = kept[g];
            __atomic_store_n(&kept[g], r, __ATOMIC_RELEASE);
            kept_gen++;
            __atomic_store_n(&creator_was_up, 0, __ATOMIC_RELEASE);
            r = NULL;
        }
        plat_mutex_unlock(&fit_lock);
    }
    free(old);
    free(r);
    if (g >= 0) rt_log("avatar hair: %s skeleton kept (%d bones, head joint at %.3f m)", g ? "female" : "male", n, y);
}

// ---- the hairstyle on show

// The hairstyle on show: the one under the grid's cursor while the grid has the focus (the creator previews it), else the
// worn one.
static uint32_t shown_row(uint64_t ui, uint32_t face) {
    uint64_t grid = LD64(ui + CREATOR_UI_GRID);
    if (grid && LD16(ui + CREATOR_UI_TAB) == CREATOR_TAB_HAIR && LD32(ui + CREATOR_UI_CATEGORY) == 0 && LD32(ui + CREATOR_UI_FOCUS) == 1) {
        uint64_t b = LD64(grid + GRID_ITEMS), e = LD64(grid + GRID_ITEMS + 8);
        uint32_t i = LD32(grid + GRID_CURSOR);
        if (b && e > b && i < (e - b) / ITEM_BYTES) return LD32(b + ITEM_BYTES * (uint64_t)i + 4);
    }
    return worn(ui, face);
}

void avatar_hair_tick(uint64_t ui) {
    static uint32_t face_was = ~0u, row_was = ~0u, gen;
    static int cross;
    __atomic_store_n(&creator_was_up, 1, __ATOMIC_RELEASE);
    if (__atomic_exchange_n(&fit_closed, 0, __ATOMIC_ACQ_REL)) face_was = row_was = ~0u, cross = 0;
    uint32_t face = LD32(ui + CREATOR_UI_FACE), row = face < FACES ? shown_row(ui, face) : 0;
    if (face == face_was && row == row_was) return;
    if (face != face_was) cross = 0;
    if (face < FACES && row_gender(row) == !face_gender(face)) cross = 1;
    face_was = face, row_was = row, gen++;
    __atomic_store_n(&fit_word, (uint64_t)gen << 32 | (uint64_t)cross << 16 | (uint64_t)(face & 0xffu) << 8 | (row & 0xffu),
                     __ATOMIC_RELEASE);
}

// ---- the decision per bone
//
// Kept per bone element, checked against everything it depends on: the element, its skin and table, the file's matrix
// (the game reuses a model's addresses for the next model), the hairstyle on show and the kept skeletons.
typedef struct { uint64_t elem, skin, tbl, word; uint32_t rig_gen; uint8_t replace; float orig[16], fix[16]; } BoneFit;
#define BONE_CACHE 4096
static BoneFit bone_fit[BONE_CACHE];

// What a skin's bone table says, once per skin: a hair (DJ_hair bones and no FC_face bone; a hair with bangs lists a few
// other FC_ bones), cut for the other gender (the hairstyle on show is, or its head joint or most of its hair bones sit
// FAR_MIN to FAR_MAX off the wearer's), and its head joint's element (0 for none).
typedef struct { int hair, cross; uint64_t head; } SkinFacts;

// A bone table's fingerprint: every bone's name offset and bind translation, to the table's end as skin_facts reads it.
static uint32_t table_print(uint64_t tbl) {
    uint32_t h = 2166136261u;
    for (int k = 0; k < HAIR_MAX_BONES; k++) {
        uint64_t el = tbl + BONE_BYTES * (uint64_t)k;
        uint32_t off = LD32(el);
        if (!off || off > BONE_NAME_MAX) break;
        h = (h ^ off) * 16777619u;
        for (int q = 12; q < 15; q++) h = (h ^ LD32(el + BONE_BIND + 4u * (unsigned)q)) * 16777619u;
    }
    return h;
}

static SkinFacts skin_facts(uint64_t tbl, const Rig *wr, int row_cross) {
    SkinFacts f = {0, 0, 0};
    int face = 0, matched = 0, far_n = 0, head_far = 0;
    uint32_t head = name_hash(HEAD_JOINT);
    for (int k = 0; k < HAIR_MAX_BONES; k++) {
        uint64_t el = tbl + BONE_BYTES * (uint64_t)k;
        uint32_t off = LD32(el);
        if (!off || off > BONE_NAME_MAX) break;
        char nm[NAME_CHARS + 1];
        uint32_t h = read_name(tbl + off, nm);
        int is_head = h == head, strand = !strncmp(nm, HAIR_BONE, strlen(HAIR_BONE));
        f.hair |= strand;
        face |= !strncmp(nm, FACE_BONE, strlen(FACE_BONE));
        if (is_head) f.head = el;
        if (!is_head && !strand) continue;
        for (int i = 0; i < wr->n; i++) {
            if (wr->name[i] != h) continue;
            double d = fabs(m4_inv(m4_from_mem(el + BONE_BIND)).m[1][3] - wr->world[i].m[1][3]);
            matched++;
            if (d > FAR_MIN && d < FAR_MAX) far_n++, head_far |= is_head;
            break;
        }
    }
    f.hair &= !face;
    // One far bone is not enough: a long ponytail's own tail bones can sit further off in a hair made for this head.
    f.cross = f.hair && (row_cross || head_far || (matched && 2 * far_n > matched));
    return f;
}

// The fitted inverse bind of one bone of a hair cut for the other gender, from the file's (og). 0 when it is left alone.
static int fit_bone(uint64_t tbl, uint64_t elem, uint64_t head_el, const Rig *wr, int female, uint32_t row, M4 og, M4 *out) {
    char nm[NAME_CHARS + 1];
    uint32_t h = read_name(tbl + LD32(elem), nm);
    M4 fx = og;
    int w = -1;
    for (int i = 0; i < wr->n && w < 0; i++)
        if (wr->name[i] == h) w = i;
    if (w >= 0) fx = m4_inv(wr->world[w]);
    else if (head_el) {   // the wearer's head joint = d * the hair's head joint; the bone moves with it
        M4 d = m4_mul(wr->world[wr->head], m4_from_mem(head_el + BONE_BIND));
        fx = m4_mul(og, m4_inv(d));
    } else return 0;
    int cap = h == name_hash(HEAD_JOINT), strand = !strncmp(nm, HAIR_BONE, strlen(HAIR_BONE)), tuned = 0;
    if (cap || strand) {
        double hj[3] = {wr->world[wr->head].m[0][3], wr->world[wr->head].m[1][3], wr->world[wr->head].m[2][3]};
        const FitTune *t = female ? NULL : cap ? &tune_cap : nm[strlen(HAIR_BONE)] == 'S' ? &tune_side : NULL;
        if (t) fx = m4_mul(fx, m4_about(t->scale, 0.0, hj, 0.0, t->up, t->forward)), tuned = 1;
        for (size_t i = 0; female && i < sizeof male_on_female / sizeof *male_on_female; i++)
            if (male_on_female[i].row == row) {
                const HairFit *v = &male_on_female[i];
                double hc[3] = {hj[0], hj[1] + HEAD_CENTER_UP, hj[2]};
                fx = m4_mul(fx, m4_about(1.0 + v->scale, v->tilt, hc, v->x, v->y, v->z)), tuned = 1;
            }
    }
    double dev = 0;
    for (int a = 0; a < 3; a++) for (int b = 0; b < 4; b++) dev = fmax(dev, fabs(fx.m[a][b] - og.m[a][b]));
    if (!(dev > FIT_MIN_CHANGE || tuned) || dev >= FIT_MAX_CHANGE) return 0;
    *out = fx;
    return 1;
}

void avatar_hair_ibind(Cpu *c, uint64_t skin, uint64_t elem) {
    uint64_t w = __atomic_load_n(&fit_word, __ATOMIC_ACQUIRE);
    if (!FIT_CROSS(w)) return;   // nothing of the other gender on show for this face
    if (fit_word_close(w)) return;
    if (!fit_on()) return;
    uint32_t face = FIT_FACE(w), row = FIT_ROW(w);
    int female = face_gender(face);
    float now[16];
    memcpy(&now[0], &c->v[2], 16); memcpy(&now[4], &c->v[3], 16); memcpy(&now[8], &c->v[4], 16); memcpy(&now[12], &c->v[6], 16);
    uint64_t tbl = LD64(skin + SKIN_BONES);
    BoneFit *e = &bone_fit[(elem / 8) % BONE_CACHE];
    plat_mutex_lock(&fit_lock);
    const Rig *wr = kept[female];
    if (!wr || !tbl) {
        plat_mutex_unlock(&fit_lock);
        return;
    }
    if (e->elem != elem || e->skin != skin || e->tbl != tbl || e->word != w || e->rig_gen != kept_gen || memcmp(e->orig, now, sizeof now)) {
        e->elem = elem, e->skin = skin, e->tbl = tbl, e->word = w, e->rig_gen = kept_gen, e->replace = 0;
        memcpy(e->orig, now, sizeof now);
        // the bones of one skin come one after another: its facts are worked out once, and again for another model loaded
        // at the same addresses (its bone table's print differs)
        static __thread struct { uint64_t skin, tbl, word; uint32_t rig_gen, print; SkinFacts f; } last;
        uint32_t print = table_print(tbl);
        if (last.skin != skin || last.tbl != tbl || last.word != w || last.rig_gen != kept_gen || last.print != print) {
            last.skin = skin, last.tbl = tbl, last.word = w, last.rig_gen = kept_gen, last.print = print;
            last.f = skin_facts(tbl, wr, row_gender(row) == !female);
        }
        M4 fx;
        if (last.f.cross && fit_bone(tbl, elem, last.f.head, wr, female, row, m4_from_floats(now), &fx)) {
            for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) e->fix[4 * j + i] = (float)fx.m[i][j];
            e->replace = 1;
        }
    }
    if (e->replace) {
        memcpy(&c->v[2], &e->fix[0], 16); memcpy(&c->v[3], &e->fix[4], 16); memcpy(&c->v[4], &e->fix[8], 16); memcpy(&c->v[6], &e->fix[12], 16);
    }
    plat_mutex_unlock(&fit_lock);
}
