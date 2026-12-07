// Extra hairstyles in the character creator's list (docs/character-creator.md; the game side is recomp/avatar_hair.py).
//
// XCX_HAIR_EXTRA lists extras as "face:row" pairs separated by commas: row is a row of ITM_AvatarHairList (1 to 141),
// face the base face (0 to 13) whose list gets it. The game builds the list in row order, so an extra sits among the
// face's own rows by its row number; the story characters' rows are then moved to the end (sort_list).
#include "avatar_hair.h"
#include "test_hooks.h"
#include "avatar_beard.h"
#include "romfs_mods.h"
#include <stdint.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include "cfg.h"
#include "host.h"
#include "platform/platform.h"
#include "input.h"
#include "input_glyphs.h"
#include <math.h>

#define MAX_EXTRA 256
#define PLACEHOLDER_ICON 1   // the first hair icon, for a row that has no icon (the builder's answer of 0) and no story slot

static struct { uint32_t faces, row; int logged; } extra[MAX_EXTRA];   // faces: bit mask, bit n = base face n
static int n_extra, parsed;
static int custom;   // XCX_HAIR_EXTRA is set: its list replaces the built-in one
// Size and place of a hair cut for the other gender (scale, lift, forward: about the wearer's head joint): the other gender's hair caps are smaller than this skull.
static const double tune_sm[3] = {1.0, 0.005, -0.043};   // the side locks' bones of a female hair on a male head
static const double tune_cm[3] = {1.06, 0.0, -0.028};   // the scalp cap's bone of a female hair on a male head
static const double tune_m[3] = {1.0, 0.0, 0.0}, tune_f[3] = {1.0, 0.0, 0.0}, tune_x[3] = {1.1, 0.01, 0.0};   // a female hair on a male head and a male hair on a female head; tune_x: the faces 12 and 13's hairs on the other female faces
static volatile uint32_t sw_gen = 1;   // another hairstyle came under the cursor: the binds decided for that hairstyle's key are decided again (the ones of the hairstyle that was left keep what they had)
static volatile uint32_t ib_gen = 1;   // another round of decisions for the hair bones (the fit); bumped when what they depend on changes
static uint32_t cur_face = 0xffffffffu;

// ---- Modify: the player's live adjustment of a hair worn on the other gender's head (the row under the creator's category list, opened with
// Minus). Every part of the hair (the whole hair, the scalp cap, the front, the sides, the tails, the other strands) has a scale, a shift
// left/right, up/down and back/forward (metres, in the model's frame about the wearer's head joint) and a tilt (degrees about the left/right axis);
// the values are changes on top of what the fit already does. Each change is logged with the absolute values, to be taken over as the fit of that hair.
enum { MG_ALL, MG_CAP, MG_FRONT, MG_SIDE, MG_TAIL, MG_REST, MG_N };
enum { MP_SCALE, MP_X, MP_Y, MP_Z, MP_TILT, MP_N };
static double mod_v[MG_N][MP_N];
// The player's changes belong to the hairstyle they were made on: each hairstyle (its row, and the wearer's gender) keeps its own set; mod_v is the set of the hairstyle under the cursor.
#define MOD_STORE 192
static struct { uint32_t key; double v[MG_N][MP_N]; } mod_store[MOD_STORE];
static int mod_nstore;
static double mod_b[MG_N][MP_N];   // what the fit of the hairstyle under the cursor starts from (avatar_hair_fits.inc); the player's changes in mod_v come on top
#include "avatar_hair_fits.inc"
static uint32_t mod_cur_key = 0xffffffffu, mod_last_key = 0xffffffffu;
static volatile uint32_t seen_acc;   // the parts the bones decided since the last change belong to (published to mod_seen a few frames later)
static volatile unsigned seen_cnt[6], seen_root;
static volatile int mod_open, mod_grp, mod_row, mod_any;
static volatile int mod_cross = 1;   // the hairstyle under the cursor was decided to be cut for the other gender: the fit's own tuning applies to it (otherwise only the player's changes do)
static volatile uint32_t mod_seen;   // the parts (bit per MG_) the bones of the hairstyle under the cursor belong to; 0 when not known yet
static const char *const mg_name[MG_N] = {"All", "Main", "Front", "Sides", "Tails", "Other strands"};
static const char *const mp_name[MP_N] = {"Scale", "Left / right", "Up / down", "Back / forward", "Tilt"};
static int cap_fix_wanted(void);
static int modify_on(void);
// The category list shows at most 7 rows (its widget has 7 row slots). On a face that already has 7 rows the Modify row is the 8th: the game's item
// vector then holds a window of 7 of the 8 rows and the window is moved by one row when the cursor wraps (avatar_hair_tick, avatar_hair_cats).
static volatile int virt_active;       // the list is windowed (8 rows, 7 shown)
static volatile int virt_off;          // the first row of the window: 0 (Style to Tips Color) or 1 (Special to Modify)
static volatile int virt_rebuild;      // the next build of the list is a scroll: use virt_off and virt_cursor
static volatile uint32_t virt_cursor;  // the window row the cursor takes after a scroll
static volatile int dialog_hide;       // the game's "Discard current edits" question is probably up (B on the category list): the overlay stays away until A or B answers it
static volatile int snd_req;           // a creator sound the UI update plays: 1 the confirm sound, 2 the back sound (ui + 0x610 / + 0x628, played by main+0x7788dc)
static volatile unsigned snd_check;    // tick_count of a check that the game itself took the A press (then it has played the confirm sound already)
static volatile unsigned tick_count;   // UI updates seen by avatar_hair_tick
static volatile unsigned dn_edge, up_edge;   // tick_count + 1 at the last Down / Up press the pad gave (0: none); read by avatar_hair_tick
static void modify_any_update(void);
static int modify_has_row(void);
static int icon_beard_built;   // what Modify edited (avatar_beard_fit_target) when the category list was built last: the picture of the Modify row follows it
// The total of the start values and the player's changes: scale as a factor of factors, the rest summed.
static double mvc(int g, int k) { return k == MP_SCALE ? (1.0 + mod_b[g][k]) * (1.0 + mod_v[g][k]) - 1.0 : mod_b[g][k] + mod_v[g][k]; }
static uint32_t grid_order[192], grid_n;   // (defined again below) the rows of the grid in the order it shows them
static int own_hair_row(uint32_t face, uint32_t row);   // one of the eight hairstyles made for this face (defined with the face table)
static void mod_load_baked(uint32_t key) {   // the start values of a hairstyle (avatar_hair_fits.inc); zero for one that has none
    memset(mod_b, 0, sizeof mod_b);
    // fitted by hand on the first male face and taken over for the faces 0 to 2 (presets 1 to 6), except for the hairstyles the face was made with: they sit right on it
    uint32_t face = cur_face;
    if (face > 13 || own_hair_row(face, key / 2)) return;
    for (int i = 0; mod_baked[i].key != 0xffffffffu; i++)
        if (mod_baked[i].key == key && (mod_baked[i].faces >> face & 1u)) {   // the first entry of the hairstyle for this face
            memcpy(mod_b, mod_baked[i].v, sizeof mod_b);
            static int logged;
            if (logged++ < 12) rt_log("avatar hair: start values of hairstyle %u loaded (face %u)", key / 2, face);
            break;
        }
}
static void mod_switch(uint32_t key) {   // another hairstyle under the cursor: keep the changes of the old one, take the new one's
    if (key == mod_cur_key) return;
    if (mod_cur_key != 0xffffffffu) {
        int at = -1;
        for (int i = 0; i < mod_nstore; i++) if (mod_store[i].key == mod_cur_key) at = i;
        if (at < 0 && mod_nstore < MOD_STORE) { at = mod_nstore++; mod_store[at].key = mod_cur_key; }
        if (at >= 0) memcpy(mod_store[at].v, mod_v, sizeof mod_v);
    }
    memset(mod_v, 0, sizeof mod_v);
    for (int i = 0; i < mod_nstore; i++) if (mod_store[i].key == key) memcpy(mod_v, mod_store[i].v, sizeof mod_v);
    mod_load_baked(key);
    mod_cur_key = key;
    modify_any_update();
}

// What part g gets in total now: the fit's own value plus the player's changes (scale as a factor, shifts in metres, tilt in degrees).
static void mod_eff(int g, double o[5]) {
    int capfix = cap_fix_wanted();
    const double *d = capfix ? tune_x : cur_face >= 7 ? tune_f : tune_m;
    double s = d[0], dy = d[1], dz = d[2];
    if (!capfix && cur_face < 7) {
        if (g == MG_CAP) { s = tune_cm[0]; dy = tune_cm[1]; dz = tune_cm[2]; }
        else if (g == MG_SIDE) { s = tune_sm[0]; dy = tune_sm[1]; dz = tune_sm[2]; }
    }
    if (!mod_cross) { s = 1.0; dy = dz = 0.0; }   // a hair of the wearer's own gender gets no tuning of the fit, only the player's
    o[MP_SCALE] = s * (1.0 + mod_v[MG_ALL][MP_SCALE]) * (g == MG_ALL ? 1.0 : 1.0 + mod_v[g][MP_SCALE]);
    for (int k = MP_X; k <= MP_TILT; k++) o[k] = (g == MG_ALL ? 0.0 : mod_v[g][k]) + mod_v[MG_ALL][k];
    o[MP_Y] += dy; o[MP_Z] += dz;
}

static void set_overlay(uint32_t face);

#define MALE_FACES 0x007fu
#define FEMALE_FACES 0x3f80u
#define NPC_FIRST 114   // the story characters' rows, 114 to 132 (no icon, no creator face)
#define NPC_LAST 132

// The creator's own hairstyles. Every face has eight hairstyles of its own (rows r0 to r0 + n - 1 of
// ITM_AvatarHairList). The three faces of a head family have the same file names for them, but the designs are not the
// same on every face (the first male preset's list and the older presets' lists each have designs the other lacks), so
// every face lists the rows of every face of its gender. group and var: from the names of the faces' hairstyle models;
// icon0: the IconID of the first row.
typedef struct { uint8_t group, var, r0, n, icon0; } FaceInfo;
static const FaceInfo fi[14] = {
    {1, 2, 1, 8, 1},    {2, 1, 9, 8, 10},   {2, 2, 17, 8, 19},  {2, 3, 25, 8, 28},  {3, 1, 33, 8, 37},
    {3, 2, 41, 8, 46},  {3, 3, 49, 8, 55},  {21, 2, 57, 8, 64}, {21, 3, 65, 8, 74}, {21, 1, 73, 8, 83},
    {22, 2, 82, 7, 93}, {22, 1, 89, 8, 102}, {23, 1, 98, 8, 111}, {23, 2, 106, 8, 120},
};
static int own_hair_row(uint32_t face, uint32_t row) { return face < 14 && row >= fi[face].r0 && row < (uint32_t)fi[face].r0 + fi[face].n; }

// The creator's hair grid is one list per gender: every hairstyle cut for the face's gender (the icons are the game's own), then the story characters of that
// gender (male rows 114 to 123, female rows 124 to 132), each with an icon slot of its own (story_slot below). Rows 115, 120 and 122 are left out: they show a bald head,
// a bare crown and a bare forehead, which are the characters' own designs and not a fit problem; XCX_HAIR_EXTRA can list them.
static void build_default(void) {
    n_extra = 0;
    for (uint32_t row = 1; row <= 141 && n_extra < MAX_EXTRA; row++) {
        if (row == 115 || row == 120 || row == 122) continue;
        // Each gender's list holds the hairstyles cut for it: the creator's rows and bonus rows of that gender, and the story characters of it (male rows
        // 114 to 123, female rows 124 to 132). A hair on the other gender's head is fitted in this file too (the fit tables), but is not listed until its fits are done:
        // XCX_HAIR_EXTRA lists any row on any face.
        int male_row = row <= 56 || (row >= 134 && row <= 136) || (row >= 114 && row <= 123);
        extra[n_extra].faces = male_row ? 0x007fu : 0x3f80u;
        extra[n_extra].row = row;
        extra[n_extra].logged = 0;
        n_extra++;
    }
}

// The face part of a pair is a number (0 to 13), or a letter for several faces: m = the male faces 0 to 6,
// f = the female faces 7 to 13, a = all. XCX_HAIR_EXTRA=none turns the extras off.
static void parse(void) {
    if (parsed) return;
    parsed = 1;
    const char *s = cfg_get("XCX_HAIR_EXTRA");
    custom = s != NULL;
    if (!s) {
        build_default();
        s = "";
    } else if (!strcmp(s, "none")) {
        s = "";
    }
    while (s && *s && n_extra < MAX_EXTRA) {
        char *end;
        uint32_t mask;
        if (*s == 'm') { mask = 0x007fu; end = (char *)s + 1; }
        else if (*s == 'f') { mask = 0x3f80u; end = (char *)s + 1; }
        else if (*s == 'a') { mask = 0x3fffu; end = (char *)s + 1; }
        else {
            unsigned long face = strtoul(s, &end, 10);
            if (end == s || face > 13) break;
            mask = 1u << face;
        }
        if (*end != ':') break;
        s = end + 1;
        unsigned long row = strtoul(s, &end, 10);
        if (end == s || row == 0 || row > 141) break;
        extra[n_extra].faces = mask;
        extra[n_extra].row = (uint32_t)row;
        n_extra++;
        s = end;
        if (*s == ',') s++;
    }
    if (n_extra) rt_log("avatar hair: %d extra hairstyle rows", n_extra);
}

// IconNo (the cell of the icon sheet) of each IconID, rows of MNU_AvrIconHairList; 16 cells per sheet row
static const uint8_t icon_no[129] = {
    0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30,
    31, 32, 33, 34, 0, 35, 36, 37, 38, 39, 40, 41, 42, 0, 51, 52, 53, 54, 55, 56, 57, 58, 0, 43, 44, 45, 46, 47, 48, 49,
    50, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 19, 20, 21, 22, 23, 24, 25, 26, 27, 10, 11, 12, 13, 14, 15, 16, 17, 18, 28, 29,
    30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 0, 55, 56, 57,
    58, 59, 60, 61, 62, 0,
};
static const uint8_t palette[16][3] = {   // odd values only: a BC7 block's p-bit makes them odd (bc7_solid)
    {255, 1, 1}, {255, 127, 1}, {255, 255, 1}, {127, 255, 1}, {1, 191, 1}, {1, 191, 127}, {1, 255, 255}, {1, 127, 255},
    {1, 1, 255}, {127, 1, 255}, {255, 1, 191}, {255, 127, 191}, {255, 255, 255}, {127, 127, 127}, {127, 63, 1}, {1, 1, 1},
};

// ---- the story characters' rows: an icon of their own each
//
// ITM_AvatarHairList gives rows 114 to 132 no IconID, and every cell of both icon sheets is a creator hairstyle, so each of the 16 listed story rows (114, 116 to 119, 121, 123 to 132;
// 115, 120 and 122 are left out of the list) gets a *slot* instead: a small square of cell 63, the one spare cell of the female sheet (the male sheet has five, 59 to 63). The game picks
// the picture of an icon by its sprite index: the IconNo of the icon id (main+0x546aec) goes to the cell pane's sprite pane (main+0x5a8400 and main+0x700055fec0), which keeps it as
// the pane's sprite index (u16 at +0x34c, clamped to the sprite count at +0x34e), and the pane's draw (main+0xa2aff4) looks the sprite up in a table of 28 byte entries of the layout file
// (sprite index * 28; the entry's floats become the vertex record's texture coordinates, a scale and an offset into the sheet). The table is not built from the texture's size, so a taller
// sheet would need every entry rewritten. Instead the story rows get virtual sprite indices (STORY_CELL0 and up, beyond the pane's count): the hook after the pane's read of its index
// (avatar_hair_sprite_index) swaps in sprite 0 so the draw neither clamps the index nor reads past the table, and the hook after the record's last store (avatar_hair_sprite_uv) writes the slot's rectangle over it.
// The game's own widgets draw, dim, frame and fade the icon as they do any other.
//
// A slot is a square of STORY_PITCH texels (6 BC7 blocks at level 0, 3 at level 1; both levels are painted) at (slot % 4, slot / 4) of the cell, so one cell holds 16. A slot gets one colour now
// (story_paint); a real picture goes in the same square later (encode a STORY_PITCH x STORY_PITCH RGBA tile into its blocks as avatar_beard.c's cell_pic and bc7_fit do for the
// facial-hair pictures). More room than one cell: the male sheet's cells 59 to 62 are free as well, but the facial-hair grids paint over them while they are on show.
#define STORY_N 16
#define STORY_ID 0x5000u        // the icon id the IconID reader answers for a story row: STORY_ID + its slot
#define STORY_CELL0 0x7000u     // the virtual sprite index of slot 0
#define STORY_CELL 63           // the sheet's cell that holds the slots (both sheets)
#define STORY_PITCH 24          // texels of a slot's square
static const uint8_t story_rows[STORY_N] = {114, 116, 117, 118, 119, 121, 123, 124, 125, 126, 127, 128, 129, 130, 131, 132};
static int story_slot(uint32_t row) {
    for (int i = 0; i < STORY_N; i++) if (story_rows[i] == row) return i;
    return -1;
}
// The slot's texture coordinates on the 1664 x 416 sheet, as the sprite table keeps them: a scale (u, v) then an offset (u, v). The rectangle is the square inset by a texel, so a
// bilinear sample stays inside its own blocks.
static void story_uv(int slot, float f[4]) {
    float x = (float)((STORY_CELL % 16) * 104 + slot % 4 * STORY_PITCH + 1), y = (float)((STORY_CELL / 16) * 104 + slot / 4 * STORY_PITCH + 1), n = (float)(STORY_PITCH - 2);
    f[0] = n / 1664.f; f[1] = n / 416.f; f[2] = x / 1664.f; f[3] = y / 416.f;
}

static int listed(uint32_t face, uint32_t row) {
    for (int i = 0; i < n_extra; i++)
        if (extra[i].row == row && face <= 13 && (extra[i].faces >> face & 1u)) return 1;
    return 0;
}

static uint64_t cur_builder;   // the hair list builder's object (list face at +0xbe0), noted at each build
static void driver_start(void);
static int ui_live(void);
static volatile unsigned builder_tick;   // frame_step_ticks() at the last list build
static volatile int builder_seen;

// The creator is up: its per-frame update ran lately, or its list was just built (the build comes before the first update). The hooks on
// the game's table readers and on the skinning step answer only then, so a hair in the field (the player's own avatar, story characters,
// NPCs) is left as the game made it.
static volatile unsigned cu_at = ~0u;   // creator_up's answer is kept for the tick it was worked out in; anything that makes the creator live resets it
static volatile int cu_answer;
static int creator_up(void) {   // asked for every bone of every skin the game poses: worked out once per tick (the state word's page check is a system call on Windows)
    unsigned now = (unsigned)frame_step_ticks();
    if (now == cu_at) return cu_answer;
    int v = ui_live() || (builder_seen && now - builder_tick < 20);
    cu_answer = v; cu_at = now;
    return v;
}

void avatar_hair_face(uint64_t self, uint64_t face) {
    parse();
    cur_builder = self;
    builder_tick = (unsigned)frame_step_ticks(); builder_seen = 1; cu_at = ~0u;
    driver_start();
    if ((uint32_t)face != cur_face) {
        rt_log("avatar hair: list built for face %u", (uint32_t)face);
        cur_face = (uint32_t)face;
        set_overlay(cur_face);
    }
    (void)self;
}

// The face whose own list the game puts a row on: the eight rows of each face, and the bonus rows (133 to 141).
static int native_face(uint32_t row) {
    static const int8_t bonus[9] = {10, 0, 1, 2, 9, 7, 8, 7, 10};   // rows 133 to 141
    for (int f = 0; f < 14; f++) if (row >= fi[f].r0 && row < (uint32_t)fi[f].r0 + fi[f].n) return f;
    return row >= 133 && row <= 141 ? bonus[row - 133] : -1;
}

int avatar_hair_avt(Cpu *c) {
    if (!n_extra || cur_face == 0xffffffffu || !creator_up()) return 0;
    uint32_t row = LD32(c->x[0]);
    for (int i = 0; i < n_extra; i++) {
        if (cur_face > 13 || !(extra[i].faces >> cur_face & 1u) || extra[i].row != row) continue;
        if (!extra[i].logged && row >= NPC_FIRST && row <= NPC_LAST) {
            extra[i].logged = 1;
            rt_log("avatar hair: row %u is in the list of face %u (loop index %u)", row, cur_face, (unsigned)c->x[22]);
        }
        c->x[0] = cur_face;
        return 1;
    }
    return 0;
}

// The IconID reader: a story character's row answers with the icon id of its slot (STORY_ID + slot), which the cell lookup (avatar_hair_story_cell) turns into the slot's virtual
// sprite index. c->x[0] points at the row's handle (its first word is the row number).
int avatar_hair_iconid(Cpu *c) {
    if (avatar_beard_iconid(c)) return 1;   // a facial-hair style item's virtual row (native icons, runtime/avatar_beard.c)
    if (!n_extra || cur_face > 13 || !creator_up()) return 0;
    int slot = story_slot(LD32(c->x[0]));
    if (slot < 0) return 0;
    c->x[0] = STORY_ID + (uint32_t)slot;
    return 1;
}

// The cell lookup's answer for a story slot's icon id (called by avatar_beard_iconno, which owns the hook at main+0x546aec): the slot's virtual sprite index, or 0 when id is not one.
uint32_t avatar_hair_story_cell(uint32_t id) {
    return id >= STORY_ID && id < STORY_ID + STORY_N ? STORY_CELL0 + (id - STORY_ID) : 0;
}

// The instruction after the list builder's IconID answer: 0 (a row with no icon) becomes the first icon.
uint64_t avatar_hair_icon(uint64_t icon) {
    return n_extra && (icon & 0xffff) == 0 ? PLACEHOLDER_ICON : icon;
}

// After the picture pane's read of its sprite index (main+0xa2aff4, `ldrh w9, [x0, #0x34c]`; the pane's count of sprites is the u16 at +0x34e): a story slot's virtual index would be
// clamped to the last sprite (and the clamp is stored back into the pane), so the draw reads entry 0 instead and the pane keeps the virtual index; avatar_hair_sprite_uv puts the slot's
// rectangle over what that read produced.
uint64_t avatar_hair_sprite_index(uint64_t idx) {
    return idx >= STORY_CELL0 && idx < STORY_CELL0 + STORY_N ? 0 : idx;
}

// After the draw's last store of the sprite's floats into the vertex record (main+0xa2b160; the record in x8, the pane in x0): a story slot's sprite index gets the slot's rectangle.
void avatar_hair_sprite_uv(uint64_t rec, uint64_t pane) {
    uint32_t idx = LD16(pane + 0x34c);
    if (idx < STORY_CELL0 || idx >= STORY_CELL0 + STORY_N) {
        static int trace = -1;
        static uint64_t seen;
        if (trace < 0) trace = test_key("XCX_HAIR_TRACE") != 0;
        if (trace && idx < 64 && !(seen >> idx & 1)) {   // what the sprite table keeps for the real cells (to check story_uv's reading of it)
            seen |= 1ull << idx;
            float f[8];
            memcpy(f, (const void *)(uintptr_t)rec, sizeof f);
            rt_log("avatar hair: sprite %u of %u (pane %#llx) is %.5f %.5f %.5f %.5f | %.5f %.5f %.5f %.5f", idx, (unsigned)LD16(pane + 0x34e), (unsigned long long)pane, f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]);
        }
        return;
    }
    float f[4];
    story_uv((int)(idx - STORY_CELL0), f);
    memcpy((void *)(uintptr_t)(rec + 0x10), f, sizeof f);
}

// The creator's grid builds its own array of items, one 12-byte entry {u16 kind, u32 row, u16 flags} per listed row in row
// order (the loop at main+0x76ea00, array at the grid object +0x850 to +0x858), and then selects the entry of the current
// hairstyle by its position in that order (the UI's word +0x70c, handed to the widget at main+0x76de70). Moves the story
// characters' entries to the end, keeping the order of the others, and returns the position the current hairstyle then has.
#define ITEM_BYTES 12
#define MAX_ITEMS 192
// 0 = a row of the face's gender (the creator's own rows and the bonus rows), 1 = the other gender's, 2 = a story character's.
static int row_group(uint32_t face, uint32_t row) {
    if (row >= NPC_FIRST && row <= NPC_LAST) return 2;
    int male_row = row <= 56 || (row >= 134 && row <= 136);
    return male_row == (face < 7) ? 0 : 1;
}
static uint32_t natural_rows(uint32_t face, uint32_t *out) {   // the rows of face's list, ascending
    uint32_t n = 0;
    for (uint32_t r = 1; r <= 141 && n < MAX_ITEMS; r++)
        if ((r >= fi[face].r0 && r < fi[face].r0 + fi[face].n) || listed(face, r)) out[n++] = r;
    return n;
}

// Entry of the HigeType reader (x0 = the base face's row handle). The creator's category list asks it (return address
// main+0x76d814) which beard categories a face has: 0 none, 1 Mustache, 2 Mustache and Beard. A male face answers 2 so
// every male face has both. Returns 1 when it answered (the reader must return at once). Off unless XCX_HAIR_BEARDS is set:
// the beard and mustache are part of each head's own assets (the older faces show them, the faces 0 to 2 lack some), so the
// extra tabs only offer choices that do not show on those heads.
int avatar_hair_hige(Cpu *c) {
    if (c->x[30] != 0x700076d814ull) return 0;   // the creator's category list is the only caller from this address; not gated on creator_up(), which is still false the first time the hair tab opens
    // On when XCX_HAIR_BEARDS is set (0 turns it off), else when the beard mod (tools/beard_mod.py) is installed: its head
    // models give faces 0 to 2 the facial hair they lack, so the tabs then show something on every male face.
    const char *env = cfg_get("XCX_HAIR_BEARDS");
    if (env ? *env == '0' : !romfs_mod_file("chr/fc/fc111002.wimdo", NULL, 0)) return 0;
    uint32_t face = LD32(c->x[0]);
    if (face > 6) return 0;
    c->x[0] = 2;
    return 1;
}

static uint64_t cur_grid;   // the creator's grid widget (UI + 0x3f38), noted when its items are built

// Entry of the grid widget's "set the cursor" call: for the creator's grid the scroll flag (w2) is raised, so a cursor below
// the first page of a long list scrolls into view. The game's own lists fit one page and every caller passes 0 or 1.
static uint64_t cur_ui;   // the creator's UI object (defined again below)
void avatar_hair_setcursor(Cpu *c) {
    static int logged_calls;
    if (cur_grid && c->x[0] == cur_grid && logged_calls++ < 60)
        rt_log("avatar hair: set cursor item %u flag %u (the UI's position word %u)", (unsigned)c->x[1], (unsigned)c->x[2], cur_ui ? LD32(cur_ui + 0x70c) : 0u);
    if (cur_grid && c->x[0] == cur_grid && (uint32_t)c->x[2] == 0) c->x[2] = 1;
}

static uint64_t cur_ui;   // the creator's UI object, noted when the grid's items are built
static void ui_stamp(void);   // the UI is live now (below, with hair_tab_active)
static uint32_t grid_order[192], grid_n;   // the rows of the grid in the order it shows them

static volatile uint32_t worn_row, worn_face;   // the worn hairstyle's row (a pick, or the preset's own) and the face it is worn on
static volatile int worn_valid;
static volatile int fresh_pick = 1;   // the preset's hairstyle has not been looked up yet: the game's position word is still the one it worked out from the preset (in the face's own list)

uint64_t avatar_hair_items(uint64_t ui, uint64_t index) {
    uint32_t face = LD32(ui + 0x7c8);
    cur_ui = ui;
    ui_stamp();
    cur_grid = face <= 13 ? LD64(ui + 0x3f38) : 0;
    if (!n_extra || face > 13 || face != cur_face) return index;
    uint64_t grid = LD64(ui + 0x3f38);
    if (!grid) return index;
    uint64_t b = LD64(grid + 0x850), e = LD64(grid + 0x858);
    if (e <= b || (e - b) % ITEM_BYTES || (e - b) / ITEM_BYTES > MAX_ITEMS) return index;
    uint32_t n = (uint32_t)((e - b) / ITEM_BYTES), want[MAX_ITEMS], nw = natural_rows(face, want);
    if (n != nw) return index;                    // not the hairstyle grid of this face
    uint32_t row[MAX_ITEMS], w[MAX_ITEMS][3], k = 0;
    int natural = 1, ordered = 1;
    for (uint32_t i = 0; i < n; i++) row[i] = LD32(b + ITEM_BYTES * (uint64_t)i + 4);
    for (uint32_t i = 0; i < n; i++) natural &= row[i] == want[i];
    // the order this function leaves: the face's gender, then the other gender, then the story characters' rows
    uint32_t order[MAX_ITEMS];
    for (int g = 0; g < 3; g++)
        for (uint32_t i = 0; i < nw; i++)
            if (row_group(face, want[i]) == g) order[k++] = want[i];
    for (uint32_t i = 0; i < n; i++) ordered &= row[i] == order[i];
    grid_n = nw;
    for (uint32_t i = 0; i < nw; i++) grid_order[i] = order[i];
    if (!natural && !ordered) return index;       // some other arrangement: leave it alone
    if (natural) {
        for (uint32_t i = 0; i < n; i++) {        // rewrite the entries in the new order
            uint32_t from = 0;
            while (row[from] != order[i]) from++;
            for (int q = 0; q < 3; q++) w[i][q] = LD32(b + ITEM_BYTES * (uint64_t)from + 4u * q);
        }
        for (uint32_t i = 0; i < n; i++)
            for (int q = 0; q < 3; q++) ST32(b + ITEM_BYTES * (uint64_t)i + 4u * q, w[i][q]);
        static int logged;
        if (!logged++) rt_log("avatar hair: the grid's entries ordered by gender and story characters (%u entries)", n);
    }
    // An item of the other gender's carries that gender's flag word (+8, the avatar's gender word UI+0x6d0 for the hair items the game builds), so the cell pane draws
    // it from the other gender's icon sheet: the one list shows both genders' own icons.
    {
        uint32_t wf = LD32(ui + 0x6d0);
        static uint32_t logged_wf = ~0u;
        for (uint32_t i = 0; i < n; i++) ST16(b + ITEM_BYTES * (uint64_t)i + 8, row_group(face, order[i]) == 1 ? (wf ^ 1u) : wf);
        if (logged_wf != (wf | face << 8)) { logged_wf = wf | face << 8; rt_log("avatar hair: face %u, the avatar's gender word is %u; the other gender's items carry %u", face, wf, wf ^ 1u); }
    }
    // The game's position word (UI+0x70c) is not one kind of number: the record loader (main+0x769ee0, run by every apply and by the tab's entry routine) works it out as the
    // position among the rows that pass the face compare, in row order; the pick handler (main+0x778b90) writes the cursor's position in the grid's own array instead; and
    // for a preset the loader runs before this list exists, so it counts in the face's own list (its eight rows, then the bonus rows). With the wearer's gender sorted first the
    // grid's order is not row order, so the worn hairstyle is kept as a row: noted at a pick (avatar_hair_picked) or taken from the preset's own position the first time, and
    // the word is written back as the position in this list's order.
    uint32_t target = ~0u;
    if (worn_valid && worn_face == face) target = worn_row;
    else if (fresh_pick) {
        static const uint8_t bonus_m[] = {134, 135, 136}, bonus_f[] = {133, 137, 138, 139, 140, 141};
        const uint8_t *bonus = face < 7 ? bonus_m : bonus_f;
        uint32_t nb = face < 7 ? sizeof bonus_m : sizeof bonus_f;
        if (index < fi[face].n) target = fi[face].r0 + index;
        else if (index - fi[face].n < nb) target = bonus[index - fi[face].n];
    } else if (index < n) target = order[index];
    for (uint32_t i = 0; i < n; i++)
        if (order[i] == target) {
            static uint32_t last_logged = ~0u;
            if (last_logged != (face << 16 | i)) { last_logged = face << 16 | i; rt_log("avatar hair: face %u, the game's position %u of the worn hairstyle is row %u, at position %u of the list", face, (unsigned)index, target, i); }
            ST32(ui + 0x70c, i);
            worn_row = target; worn_face = face; worn_valid = 1; fresh_pick = 0;
            return i;
        }
    return index;
}

// After the pick handler stores the grid's cursor position as the position word (main+0x778c10): the picked row is the worn hairstyle now.
void avatar_hair_picked(uint64_t ui, uint32_t row) {
    worn_row = row; worn_face = LD32(ui + 0x7c8); worn_valid = 1; fresh_pick = 0;
}

// ---- the painted cells

#define SHEET_W 1664
#define SHEET_H 416
#define CELLS_PER_ROW 16
#define CELL_BLOCKS 26   // a cell is 104 texels, 26 BC7 blocks, at level 0

static PlatMutex ov_lock = PLAT_MUTEX_INIT;
// Per icon sheet (0 male, 1 female; both are on show in the one list):
static uint8_t ov_num[2][64];   // per icon cell, the first of the two presets the hairstyle belongs to (1 to 13; 0 none): painted as two numbers at the bottom left
static uint8_t ov_bad[2][40];   // the cells of the hairstyles that still do not fit, marked with an X
static int n_bad[2];
static uint32_t ov_gen = 1;
// FNV-1a of level 0 of the male and the female icon sheet as the 2.0.0 game stores it (read from the game, see the log line
// below); only these two textures are painted.
static const uint64_t sheet_hash[2] = {0x51de74fc5fa76839ull, 0xc542aeaf3f7ce8daull};

// Rows of ITM_AvatarHairList that still do not sit right get an X on their icon, so that a hair that looks wrong without one is a fit that did not apply.
// None are left: the male crops and buzz cuts that carried one on a female head (rows 26, 33, 34, 44 to 47, 49, 50, 53 to 56) got start values
// for the female faces (runtime/avatar_hair_fits.inc, the block "Male hairs on a female wearer"). The lists stay so that a row can be marked again.
static const uint8_t bad_female_on_male[] = {0};   // none: since the fix for hairs with bangs every female hair fits a male head
static const uint8_t bad_male_on_female[] = {0};   // none: see above
static const uint8_t bad_buzz[] = {0};

// The two presets of the creator's first screen (numbered 1 to 14 in the order of its grid, per gender) that share each face (docs/character-creator.md): the
// first one's number, the second is the next.
static const uint8_t face_preset[14] = {1, 3, 5, 7, 9, 13, 11, 1, 5, 3, 7, 9, 11, 13};

static int row_cell(uint32_t row) {   // the cell of a creator row's icon in its gender's sheet, -1 for a row without one
    for (int f = 0; f < 14; f++)
        if (row >= fi[f].r0 && row < (uint32_t)fi[f].r0 + fi[f].n) return icon_no[fi[f].icon0 + (row - fi[f].r0)];
    return -1;
}

// The overlay for the list of face: on each of the two icon sheets, the hairstyles to mark and the preset numbers.
static void set_overlay(uint32_t face) {
    uint8_t bad[2][sizeof ov_bad[0]];
    int nb[2] = {0, 0};
    int wearer_male = face < 7;
    for (int sh = 0; sh < 2; sh++) {
        const uint8_t *tab = sh == 0 ? bad_male_on_female : bad_female_on_male;
        size_t len = sh == 0 ? sizeof bad_male_on_female : sizeof bad_female_on_male;
        if ((sh == 0) == wearer_male) len = 0;   // a hair of the wearer's own gender sits right (only the buzz cuts below)
        for (size_t i = 0; i < len && nb[sh] < (int)sizeof bad[sh]; i++) { int c = row_cell(tab[i]); if (c >= 0) bad[sh][nb[sh]++] = (uint8_t)c; }
        if (sh == 0)
            for (size_t i = 0; i < sizeof bad_buzz && nb[sh] < (int)sizeof bad[sh]; i++) { int c = row_cell(bad_buzz[i]); if (c >= 0) bad[sh][nb[sh]++] = (uint8_t)c; }
    }
    uint8_t num[2][sizeof ov_num[0]];
    memset(num, 0, sizeof num);
    for (int f = 0; f < 14; f++)
        for (int i = 0; i < fi[f].n; i++) { unsigned c = icon_no[fi[f].icon0 + i]; if (c < sizeof num[0]) num[f >= 7][c] = face_preset[f]; }
    plat_mutex_lock(&ov_lock);
    if (nb[0] != n_bad[0] || nb[1] != n_bad[1] || memcmp(bad[0], ov_bad[0], (size_t)nb[0]) || memcmp(bad[1], ov_bad[1], (size_t)nb[1]) || memcmp(num, ov_num, sizeof num)) {
        memcpy(ov_num, num, sizeof num);
        for (int sh = 0; sh < 2; sh++) { memcpy(ov_bad[sh], bad[sh], (size_t)nb[sh]); n_bad[sh] = nb[sh]; }
        ov_gen++;
    }
    plat_mutex_unlock(&ov_lock);
}

uint32_t avatar_icon_gen(void) { return __atomic_load_n(&ov_gen, __ATOMIC_RELAXED); }
void avatar_icon_changed(void) { plat_mutex_lock(&ov_lock); ov_gen++; plat_mutex_unlock(&ov_lock); }

// A BC7 block that is one colour: mode 6, both endpoints the colour (its p-bits are 1, so the 8-bit channels are odd),
// every index 0.
static void bc7_solid(uint8_t *b, uint8_t r, uint8_t g, uint8_t bl) {
    unsigned __int128 v = (unsigned __int128)1 << 6;
    unsigned c[8] = {r >> 1, r >> 1, g >> 1, g >> 1, bl >> 1, bl >> 1, 127, 127};
    for (int i = 0; i < 8; i++) v |= (unsigned __int128)c[i] << (7 + 7 * i);
    v |= (unsigned __int128)3 << 63;
    for (int i = 0; i < 16; i++) b[i] = (uint8_t)(v >> (8 * i));
}

// A BC7 block of two colours (mode 6, p-bits 1, so the endpoints are odd values): pixel i is colour b when bit i of mask is set. Index 15 is
// endpoint 1 and 0 endpoint 0; the first pixel has a 3-bit index, so a block whose first pixel is colour b swaps the endpoints.
static void bc7_two(uint8_t *blk, const uint8_t a[3], const uint8_t b[3], unsigned mask) {
    int swap = mask & 1;
    const uint8_t *e0 = swap ? b : a, *e1 = swap ? a : b;
    unsigned __int128 v = (unsigned __int128)1 << 6;
    unsigned c[8] = {e0[0] >> 1, e1[0] >> 1, e0[1] >> 1, e1[1] >> 1, e0[2] >> 1, e1[2] >> 1, 127, 127};
    for (int i = 0; i < 8; i++) v |= (unsigned __int128)c[i] << (7 + 7 * i);
    v |= (unsigned __int128)3 << 63;
    for (int p = 1; p < 16; p++)
        if ((mask >> p & 1) ^ (unsigned)swap) v |= (unsigned __int128)15 << (68 + 4 * (p - 1));
    for (int i = 0; i < 16; i++) blk[i] = (uint8_t)(v >> (8 * i));
}

// The marker of a hairstyle that does not fit yet: a red square with a white border and a white X, nb x nb blocks at the bottom left of a cell.
static void badge_paint(uint8_t *dst, uint32_t rb, uint32_t x0, uint32_t y0, uint32_t nb) {
    static const uint8_t red[3] = {191, 11, 11}, white[3] = {255, 255, 255};
    float n = (float)(4 * nb);
    for (uint32_t by = 0; by < nb; by++)
        for (uint32_t bx = 0; bx < nb; bx++) {
            unsigned mask = 0;
            for (uint32_t py = 0; py < 4; py++)
                for (uint32_t px = 0; px < 4; px++) {
                    float u = ((float)(bx * 4 + px) + 0.5f) / n, v = ((float)(by * 4 + py) + 0.5f) / n;
                    int ink = u < 0.1f || u > 0.9f || v < 0.1f || v > 0.9f || fabsf(u - v) < 0.12f || fabsf(u + v - 1.0f) < 0.12f;
                    if (ink) mask |= 1u << (py * 4 + px);
                }
            bc7_two(dst + (size_t)(y0 + by) * rb + (size_t)(x0 + bx) * 16, red, white, mask);
        }
}

// A number badge: the digits of n (3 x 5 dots, each dot s x s texels) in white. The blocks that hold the digits are two-colour blocks of the icon's own
// dark background, so only the digits show; the badge is as small as its digits (with a texel of margin). *bw and *bh give its size in blocks.
static void number_size(unsigned n, int s, uint32_t *bw, uint32_t *bh) {
    int nd = n >= 10 ? 2 : 1;
    *bw = (uint32_t)((nd * 3 * s + (nd - 1) * s + 2 + 3) / 4);
    *bh = (uint32_t)((5 * s + 2 + 3) / 4);
}
static void number_paint(uint8_t *dst, uint32_t rb, uint32_t x0, uint32_t y0, unsigned n, int s) {
    static const uint8_t font[10][5] = {{7,5,5,5,7},{2,6,2,2,7},{7,1,7,4,7},{7,1,7,1,7},{5,5,7,1,1},{7,4,7,1,7},{7,4,7,5,7},{7,1,1,1,1},{7,5,7,5,7},{7,5,7,1,7}};
    static const uint8_t bg[3] = {27, 31, 39}, ink[3] = {255, 255, 255};   // the icon sheet's background is a dark grey-blue
    int digits[2], nd = 0;
    if (n >= 10) digits[nd++] = (int)(n / 10 % 10);
    digits[nd++] = (int)(n % 10);
    uint32_t nbw, nbh;
    number_size(n, s, &nbw, &nbh);
    int tw = nd * 3 * s + (nd - 1) * s, tx = ((int)nbw * 4 - tw) / 2, ty = ((int)nbh * 4 - 5 * s) / 2;
    for (uint32_t by = 0; by < nbh; by++)
        for (uint32_t bx = 0; bx < nbw; bx++) {
            unsigned mask = 0;
            for (int py = 0; py < 4; py++)
                for (int px = 0; px < 4; px++) {
                    int X = (int)bx * 4 + px, Y = (int)by * 4 + py, on = 0;
                    int row = (Y - ty) / s;
                    if (Y >= ty && row < 5)
                        for (int d = 0; d < nd; d++) {
                            int dx = X - (tx + d * 4 * s);
                            if (dx >= 0 && dx < 3 * s && (font[digits[d]][row] >> (2 - dx / s) & 1)) on = 1;
                        }
                    if (on) mask |= 1u << (py * 4 + px);
                }
            bc7_two(dst + (size_t)(y0 + by) * rb + (size_t)(x0 + bx) * 16, bg, ink, mask);
        }
}

// The story slots' squares (see "the story characters' rows"): each a block of STORY_PITCH / 4 BC7 blocks at level 0 (half of that at level 1), one colour for now.
static void story_paint(uint8_t *dst, uint32_t rb, uint32_t rows, unsigned level) {
    uint32_t cb = CELL_BLOCKS >> level, sb = (STORY_PITCH / 4) >> level;
    uint32_t cx = (STORY_CELL % CELLS_PER_ROW) * cb, cy = (STORY_CELL / CELLS_PER_ROW) * cb;
    if ((cx + cb) * 16 > rb || cy + cb > rows) return;
    for (int k = 0; k < STORY_N; k++) {
        uint32_t x0 = cx + (uint32_t)(k % 4) * sb, y0 = cy + (uint32_t)(k / 4) * sb;
        for (uint32_t y = y0; y < y0 + sb; y++)
            for (uint32_t x = x0; x < x0 + sb; x++) bc7_solid(dst + (size_t)y * rb + (size_t)x * 16, palette[k][0], palette[k][1], palette[k][2]);
    }
}
// The cell of the worn hairstyle's icon on the male sheet (the Style row of the category list shows it): the UI's position word (+0x70c) is a position in the grid's order.
// -1 when it is a female hairstyle (its cell is on the other sheet) or unknown.
int avatar_hair_worn_cell(void) {
    if (!cur_ui) return -1;
    uint32_t pos = LD32(cur_ui + 0x70c);
    if (pos >= grid_n) return -1;
    uint32_t row = grid_order[pos];
    return row <= 56 || (row >= 134 && row <= 136) ? row_cell(row) : -1;
}
uint32_t avatar_icon_patch(uint32_t w, uint32_t h, int bpb, int bw, unsigned level, uint8_t *dst, uint32_t rb, uint32_t rows) {
    static __thread int sheet = -2;   // -2 not a hair icon sheet, 0 male, 1 female
    static __thread uint32_t gen;
    static __thread uint8_t mybad[sizeof ov_bad[0]], mynum[sizeof ov_num[0]];
    static __thread int nbad;
    static __thread int small;       // 1 the Moustache icon sheet, 2 the Beard one (208 x 104, two cells; runtime/avatar_beard.c paints the row thumbnails)
    static __thread uint32_t sgen;
    if (level == 0) {
        small = 0;
        if (w == 208 && h == 104) { sgen = avatar_icon_gen(); small = avatar_beard_thumb_sheet(w, h, bpb, bw, dst, rb, rows); }
    }
    if (small) {
        if (level <= 1) avatar_beard_thumb_paint(small, dst, rb, rows, level);
        return level == 0 ? sgen + 1 : 0;
    }
    if (level == 0) {
        sheet = -2;
        if ((!n_extra && !avatar_beard_native_possible()) || w != SHEET_W || h != SHEET_H || bpb != 16 || bw != 4) return 0;
        uint64_t hash = 1469598103934665603ull;
        for (size_t i = 0, len = (size_t)rb * rows; i < len; i++) hash = (hash ^ dst[i]) * 1099511628211ull;
        sheet = hash == sheet_hash[0] ? 0 : hash == sheet_hash[1] ? 1 : -2;
        static uint64_t seen[4];
        int fresh = 1;
        for (int i = 0; i < 4; i++) fresh &= seen[i] != hash;
        if (fresh) {
            for (int i = 3; i > 0; i--) seen[i] = seen[i - 1];
            seen[0] = hash;
            rt_log("avatar hair: icon-sized texture %016llx (%s)", (unsigned long long)hash,
                   sheet < 0 ? "not a hair icon sheet" : sheet ? "female hair icons" : "male hair icons");
        }
        if (sheet >= 0) {
            plat_mutex_lock(&ov_lock);
            gen = ov_gen, nbad = n_bad[sheet];
            memcpy(mybad, ov_bad[sheet], sizeof mybad);
            memcpy(mynum, ov_num[sheet], sizeof mynum);
            plat_mutex_unlock(&ov_lock);
        }
    }
    if (sheet == -2) return 0;
    if (level <= 1) story_paint(dst, rb, rows, level);   // the story rows' slots, on both sheets (always: the rows can be listed on any face)
    if (level <= 1 && nbad) {
        uint32_t cb = CELL_BLOCKS >> level, nbk = level ? 4 : 7;
        for (int k = 0; k < nbad; k++) {
            uint32_t x0 = (mybad[k] % CELLS_PER_ROW) * cb + cb - nbk, y0 = (mybad[k] / CELLS_PER_ROW) * cb + cb - nbk;   // at the bottom right: the numbers take the left
            if ((x0 + nbk) * 16 > rb || y0 + nbk > rows) continue;
            badge_paint(dst, rb, x0, y0, nbk);
        }
    }
    if (level <= 1) {   // the presets the hairstyle belongs to: two small numbers at the bottom left of its icon
        uint32_t cb = CELL_BLOCKS >> level;
        int sc = level ? 1 : 3;
        for (uint32_t c = 0; c < sizeof mynum; c++) {
            if (!mynum[c]) continue;
            uint32_t w1, h1, w2, h2;
            number_size(mynum[c], sc, &w1, &h1);
            number_size(mynum[c] + 1u, sc, &w2, &h2);
            uint32_t x0 = (c % CELLS_PER_ROW) * cb + 1, y0 = (c / CELLS_PER_ROW) * cb + cb - h1 - 1;
            if ((x0 + w1 + 2 + w2) * 16 > rb || y0 + h2 > rows) continue;
            number_paint(dst, rb, x0, y0, mynum[c], sc);
            number_paint(dst, rb, x0 + w1 + 2, y0 + h1 - h2, mynum[c] + 1u, sc);   // two blocks apart: "1 2" does not read as twelve
        }
    }
    if (level <= 1 && sheet == 0) avatar_beard_icon_paint(dst, rb, rows, level);   // the facial-hair styles' pictures (runtime/avatar_beard.c), when a grid of them is on show
    return level == 0 ? gen + 1 : 0;
}


// ---- the helper thread: one thread (started with the first list) reads the creator's buttons for the Modify window and watches the hairstyle under the cursor.
// The hair tab is active while the UI word at +0x5fc is 5 and its style grid has the focus while the word at +0x758 is 1; the grid's cursor is its
// word at +0xc.
#define B_L (1ull << 6)
#define B_R (1ull << 7)
#define B_A 1ull
#define B_Y_BIT (1ull << 3)
#define B_RIGHT (1ull << 14)
#define B_LEFT (1ull << 12)

#define SND_BACK 0x61c     // the UI object's field of the sound the player recognised as the creator's "back" (id 4; the widgets at main+0x779200 to +0x7796cc play it)
#define SND_SLIDER 0x62c   // the field of the sound the Size tab's sliders play at each step (id 107, played by main+0x76a2bc / +0x76a4b4 in the log of a run of slider steps); id 5 (+0x620) is the tab switch

static volatile int driver_on;   // the helper thread runs
// cur_ui is the creator's UI object as last seen; nothing clears it when the creator closes and the game frees the object, so the
// threads that read it (the input driver, the overlay, the text setter) first ask whether the UI's per-frame update (avatar_hair_tick)
// ran in the last 20 ticks, as avatar_beard.c creator_live does. The "Discard current edits" box (state word +0x68 = 41) stops that
// update while it is up, so with the box up the UI counts as live for up to two minutes: the overlay keeps the window around the box and
// the driver keeps reading the pad, so the A that answers the box is not taken for a new press afterwards. The cost of that allowance is
// that a freed object whose state word happens to read 41 counts as live for up to two minutes after the creator closes.
static volatile unsigned ui_tick_seen;   // frame_step_ticks() at the last avatar_hair_tick for cur_ui (or the last list build)
static volatile int ui_ticked;
static void ui_stamp(void) { ui_tick_seen = (unsigned)frame_step_ticks(); ui_ticked = 1; cu_at = ~0u; }
static int ui_live_within(unsigned ticks) { return cur_ui && ui_ticked && (unsigned)frame_step_ticks() - ui_tick_seen < ticks; }
// The creator's UI object is freed when the creator closes (the game's Start, or leaving the screen), and its memory can be given back to the host: the
// state word is read only while the page is still committed. (Reading it unguarded crashed the game after "Begin the game with this avatar?": the text
// setter's hook asked for it with the object gone.)
static int ui_word_readable(void) {
    uint64_t a = cur_ui + 0x68, end = a + 4;
    for (uint64_t pg = a & ~0xfffull; pg < end; pg += 0x1000) {
        uint64_t pe = pg + 0x1000;
        int st = plat_mem_state(pg, pe, &pe);
        if (st != PLAT_PROT_RW && st != PLAT_PROT_READ) return 0;
    }
    return 1;
}
static int ui_live(void) { return ui_live_within(20) || (ui_live_within(7200) && ui_word_readable() && LD32(cur_ui + 0x68) == 41); }
static int hair_tab_active(void) { return ui_live() && LD16(cur_ui + 0x5fc) == 5; }
static int grid_focus(void) { return ui_live() && LD32(cur_ui + 0x758) == 1; }

// The game's "Discard current edits" question is up: the UI object's state word (+0x68) reads 41 while it is on screen (0 otherwise; found by pressing B over and over on the
// Modify row and logging the word, which the earlier guess from the B presses alone lost track of when the presses came faster than the question opened and closed).
static int dialog_up(void) { return hair_tab_active() && LD32(cur_ui + 0x68) == 41; }
int avatar_hair_dialog(void) { return dialog_up(); }

// The hair tab built again where it stands: the game's per-frame UI update (main+0x768d50) calls avatar_hair_tick, which, when a rebuild
// is waiting (the Modify row's picture or the category list's window changed), runs the tab's own entry routine (main+0x76d45c: the tab word, the category list with the hair list, the grid) on the game's
// thread. The tab is not left, so the camera and the other panels stay as they are.
static volatile int refresh_req, refresh_runs, focus_req;   // focus_req: the category list takes the focus back (state 0xd of the same routine), after the Modify window
static const uint32_t refresh_state = 0xb;   // the UI state the entry routine is given

int avatar_hair_tick(Cpu *c) {
    if (!cur_ui || c->x[0] != cur_ui) return 0;
    ui_stamp();
    tick_count++;
    {   // the parts of the hairstyle: after a change the bones are decided again; a few frames later the parts they belong to are the ones the window offers
        static uint32_t lg; static unsigned lt;
        if (ib_gen + sw_gen != lg) { lg = ib_gen + sw_gen; lt = tick_count; seen_acc = 0; memset((void *)seen_cnt, 0, sizeof seen_cnt); seen_root = 0; }
        else if (lt && tick_count >= lt + 10) {
            lt = 0;
            if (seen_acc) mod_seen |= seen_acc;   // only ever adds: a decision round that reached some bones only must not take a part (Front, other strands) out of the window and put it back on the next change
        }
    }
    {   // back at the base or gender selection (the UI's tab word is 1 or 2 there; the tabs are 3 and above): the hair fit and the player's Modify values belong to the face that was
        // being edited, so they end here. Left on, the fit goes on using the old face's skeleton and values for the next gender's model until the hair tab is built again.
        static int selecting;
        uint32_t tw = LD16(cur_ui + 0x5fc);
        if (tw < 3 && !selecting) {
            selecting = 1;
            int had = mod_any || cur_face != 0xffffffffu;
                    memset(mod_v, 0, sizeof mod_v); memset(mod_b, 0, sizeof mod_b);
            mod_nstore = 0; mod_cur_key = mod_last_key = 0xffffffffu;
            if (mod_open) { input_block_view(0); input_block(0); }   // the driver stops calling modify_input once cur_face is cleared: give the input back here
            mod_any = 0; mod_seen = 0; mod_open = 0; mod_cross = 1;
            cur_face = 0xffffffffu; cur_grid = 0;
            fresh_pick = 1; worn_valid = 0;
            ib_gen++;
            if (had) rt_log("avatar hair: back at the base selection (tab word %u): the fit and the Modify values are cleared", tw);
        } else if (tw >= 3) selecting = 0;
    }
    if (snd_check && tick_count >= snd_check) { snd_check = 0; if (mod_open && !grid_focus()) snd_req = 1; }   // A opened the window but the game did not take it: the confirm sound is ours
    if (snd_req) {
        int snd = snd_req;
        snd_req = 0;
        Cpu keep = *c;
        if (snd >= 2) {   // 2: B left the window (the sound the player heard as the creator's own "back": the slot +0x61c, id 4); 3: a value changed (the slider's slot, a guess the log checks)
            uint64_t mgr = LD64(0x7001d57598ull);
            uint32_t id = LD32(cur_ui + (snd == 2 ? SND_BACK : SND_SLIDER));
            if (mgr && id) {
                c->x[0] = mgr; c->x[1] = id; c->x[2] = 0;
                c->x[30] = 0x700040bc48ull;
                c->pc = 0x700040bc48ull;
                rt_dispatch(c);
            }
        } else {
            c->x[0] = cur_ui;
            c->x[1] = 0;
            c->x[30] = 0x70007788dcull;
            c->pc = 0x70007788dcull;
            rt_dispatch(c);
        }
        *c = keep;
    }
    if (virt_active && modify_on() && hair_tab_active() && !grid_focus() && !mod_open && !refresh_req && !focus_req) {   // the cursor wrapped past an end of the window: scroll it
        static uint32_t last_c = ~0u;
        uint32_t cc = LD32(cur_ui + 0x708);
        int wrap = last_c != ~0u && ((last_c == 6 && cc == 0) || (last_c == 0 && cc == 6));
        // a list that stops at its ends instead of wrapping: a Down at the last or an Up at the first row that moved nothing
        if (!wrap && last_c == cc && ((dn_edge && cc == 6 && tick_count > dn_edge + 2) || (up_edge && cc == 0 && tick_count > up_edge + 2))) wrap = 1;
        if (cc != last_c || wrap) dn_edge = up_edge = 0;
        if (wrap) {
            virt_off = virt_off ? 0 : 1;
            virt_cursor = virt_off ? 6 : 0;
            virt_rebuild = 1;
            refresh_req = 1;
            rt_log("avatar hair: the category list scrolls to rows %d to %d", virt_off + 1, virt_off + 7);
        }
        last_c = wrap ? ~0u : cc;
    }
    if (modify_on() && hair_tab_active() && !grid_focus() && !mod_open && !refresh_req && !focus_req && (modify_has_row() || virt_active) && avatar_beard_fit_target() != icon_beard_built) {
        // a Mustache or Beard style was picked (or a hairstyle after one) and the player is back on the category list: the Modify row shows the picture of the row it edits now,
        // so the list is built again with the focus where it is
        static unsigned last_try;
        if (tick_count > last_try + 120) { last_try = tick_count; focus_req = 1; rt_log("avatar hair: the Modify row's picture follows the row picked last (%d -> %d)", icon_beard_built, avatar_beard_fit_target()); }
    }
    int back = focus_req;
    if (!refresh_req && !back) return 0;
    if (back) focus_req = 0; else refresh_req = 0;
    if (!hair_tab_active()) return 0;
    Cpu keep = *c;
    uint32_t st_now = back ? 0xdu : refresh_state;
    if (st_now != 0xffffffffu) ST32(cur_ui + 0x68, st_now);
    c->x[0] = cur_ui;
    c->x[30] = 0x700076d45cull;
    c->pc = 0x700076d45cull;
    rt_dispatch(c);
    *c = keep;
    if (!back) refresh_runs++;
    rt_log("avatar hair: the hair tab was %s (state %u now %u)", back ? "given its focus back to the category list" : "built again in place", st_now, LD32(cur_ui + 0x68));
    return 0;
}

// The Style category's grid is open: the tab is the hair tab and the category cursor is on Style.
static int style_open(void) { return hair_tab_active() && LD32(cur_ui + 0x708) == 0; }

// Modify's controls (read from the raw pad, the game's own input is blocked while the window is open): the window opens on the Modify row of the category
// list (A on the row; faces whose list is full use Minus). Up and Down walk the rows of all parts, Left and Right change the value (held: repeating; ZL for
// fine steps, ZR for coarse ones), L and R jump to the previous or next part, Y sets the row back, X all values, B closes. The window names the buttons by the
// glyphs of the controller in use.
#define MB_B (1ull << 1)
#define MB_X (1ull << 2)
#define MB_ZL (1ull << 8)
#define MB_ZR (1ull << 9)
#define MB_MINUS (1ull << 11)
#define MB_UP (1ull << 13)
#define MB_DOWN (1ull << 15)

static void modify_any_update(void) {
    int any = 0;
    for (int g = 0; g < MG_N; g++) for (int k = 0; k < MP_N; k++) if (mod_v[g][k] != 0.0 || mod_b[g][k] != 0.0) any = 1;
    mod_any = any;
}

// ---- the Modify row of the hair tab's category list
//
// The category list is a widget (UI + 0x2918) over a vector of 36-byte items, one per category: a message id for the label at +0, a kind at +0xa
// (6 Style, 7 Special, 8 Mustache, 9 Beard, 0xa to 0xc the colours). The tab's builder (main+0x76d7b0) fills the vector and then lays the widget out for
// as many rows as there are items; avatar_hair_cats adds one more item of kind KIND_MODIFY at that point, which makes the list longer exactly as
// the Mustache and Beard rows do on the faces that have them. The game empties the grid for a kind it does not know. The window of the row is drawn by
// the host overlay (runtime/ui/menu.cpp, modify_draw); the item's label is our own text (avatar_hair_text).
#define KIND_MODIFY 0xd
#define CAT_BYTES 36
#define MODIFY_MESSAGE 0x120f   // the message id the Modify item carries: the game's "Load Game", which no row of the hair tab uses; the text setter swaps in "Modify"
static const char modify_label[] = "Modify";
static uint64_t modify_text_guest;   // guest copy of the label (the text setter takes a guest pointer)
static int cats_logged;

static int modify_on(void) {   // called per frame from the overlay and the driver: the key is read once
    static int off = -1;
    if (off < 0) { const char *e = cfg_get("XCX_HAIR_MODIFY"); off = e && *e == '0'; }
    return !custom && !off;
}

// The kind of the row whose picture the Modify row shows: Style (6) unless another row was confirmed last (the Mustache and Beard rows, once their styles can be fitted);
static uint32_t icon_kind;
static uint32_t modify_icon_kind(void) {
    int bk = avatar_beard_fit_target();   // the last style picked is a Mustache or a Beard: the Modify row shows that row's picture, as it edits that style
    if (bk) return (uint32_t)bk;
    return icon_kind ? icon_kind : 6;
}

static uint8_t virt_spare[CAT_BYTES];   // the item of the row the 7-row window leaves out

uint64_t avatar_hair_cats(uint64_t ui, uint64_t cursor) {
    cur_ui = ui;
    ui_stamp();
    virt_active = 0;
    uint32_t face = LD32(ui + 0x7c8);
    if (!modify_on() || face > 13) return cursor;
    uint64_t w = LD64(ui + 0x2918);
    if (!w) return cursor;
    uint64_t b = LD64(w + 0x498), e = LD64(w + 0x4a0), cap = LD64(w + 0x4a8);
    if (e <= b || (e - b) % CAT_BYTES || (e - b) / CAT_BYTES > 7) return cursor;
    uint32_t n = (uint32_t)((e - b) / CAT_BYTES);
    if (!cats_logged) {   // once: the items as the game built them
        cats_logged = 1;
        for (uint32_t i = 0; i < n; i++) {
            uint64_t it = b + (uint64_t)i * CAT_BYTES;
            rt_log("avatar hair: category item %u: id %#x count %u w8 %u kind %u wc %u b14 %u b32 %u", i, LD16(it), LD32(it + 4), LD16(it + 8), LD16(it + 0xa), LD16(it + 0xc), LD8(it + 0xe), LD8(it + 0x20));
        }
        rt_log("avatar hair: category vector begin %#llx end %#llx cap %#llx", (unsigned long long)b, (unsigned long long)e, (unsigned long long)cap);
    }
    {   // the Style row's picture is the worn hairstyle's icon: an item {+4 the hair row, +0xc the icon kind 5, +0xe the flags word}; a hairstyle of the other gender is drawn from that gender's sheet
        uint32_t wf = LD32(ui + 0x6d0) & 0xffu;
        for (uint32_t i = 0; i < n; i++) {
            uint64_t it = b + (uint64_t)i * CAT_BYTES;
            if (LD16(it + 0xc) == 5 && LD16(it + 0xa) == 6) ST8(it + 0xe, row_group(face, LD32(it + 4)) == 1 ? (wf ^ 1u) : wf);
        }
    }
    avatar_beard_cat_items(b, n);   // the Mustache and Beard rows' thumbnails: the cell the picked style is painted on
    if (LD16(e - CAT_BYTES + 0xa) == KIND_MODIFY) return cursor;
    // the template of the Modify item: the row whose picture it should show (modify_icon_kind: Style, later the Mustache or Beard row the player confirmed), else the Roots & Tips
    // Color item (a row with a colour swatch), else the first one; plain data, copied by value like the game's own vector code does. Only a swatch template has its count zeroed.
    uint32_t tpl = 0, want = modify_icon_kind(), found = 0;
    for (uint32_t i = 0; i < n && !found; i++) if (LD16(b + (uint64_t)i * CAT_BYTES + 0xa) == want) { tpl = i; found = 1; }
    for (uint32_t i = 0; i < n && !found; i++) if (LD16(b + (uint64_t)i * CAT_BYTES + 0xa) == 12) { tpl = i; found = 1; }
    icon_beard_built = avatar_beard_fit_target();
    int swatch = LD8(b + (uint64_t)tpl * CAT_BYTES + 0x20) != 0;
    if (n < 7) {   // room in the widget: the Modify row is one more row
        if (e + CAT_BYTES > cap) { rt_log("avatar hair: no room for the Modify item (%u items, capacity %llu)", n, (unsigned long long)((cap - b) / CAT_BYTES)); return cursor; }
        for (uint32_t i = 0; i < CAT_BYTES; i += 4) ST32(e + i, LD32(b + (uint64_t)tpl * CAT_BYTES + i));
        ST16(e + 0, MODIFY_MESSAGE); if (swatch) ST32(e + 4, 0); ST16(e + 0xa, KIND_MODIFY);
        ST64(w + 0x4a0, e + CAT_BYTES);
        rt_log("avatar hair: the Modify row was added to the category list (now %u rows)", n + 1);
        return cursor;
    }
    // 7 rows: the widget cannot hold an 8th (row slots, panes mc_List01 to 07 and the layouts lay01 to lay05 are all there is). The list becomes 8 rows of which 7 show.
    uint8_t all[8][CAT_BYTES];
    for (uint32_t i = 0; i < 7; i++) for (uint32_t k = 0; k < CAT_BYTES; k++) all[i][k] = LD8(b + (uint64_t)i * CAT_BYTES + k);
    memcpy(all[7], all[tpl], CAT_BYTES);
    all[7][0] = MODIFY_MESSAGE & 0xff; all[7][1] = MODIFY_MESSAGE >> 8;
    if (swatch) memset(all[7] + 4, 0, 4);
    all[7][0xa] = KIND_MODIFY; all[7][0xb] = 0;
    int off = virt_rebuild ? virt_off : 0;
    uint32_t cur = virt_rebuild ? virt_cursor : (uint32_t)cursor;
    virt_rebuild = 0;
    if (cur > 6) cur = 0;
    for (uint32_t i = 0; i < 7; i++) for (uint32_t k = 0; k < CAT_BYTES; k++) ST8(b + (uint64_t)i * CAT_BYTES + k, all[off + i][k]);
    memcpy(virt_spare, all[off ? 0 : 7], CAT_BYTES);   // the row outside the window: the 8th pane shows it (avatar_hair_listlay)
    virt_off = off; virt_active = 1;
    ST32(ui + 0x708, cur);
    rt_log("avatar hair: the category list has 8 rows, showing rows %d to %d, cursor on row %u", off + 1, off + 7, cur);
    return cur;
}

// The 8-row list. The widget holds 7 rows: its pane buttons are a fixed array of 7 at +0x1c0 (the count follows at +0x348)
// and its row data 7 x 0x90 from +0x4d0, and it sits inside the UI object (ui + 0x2058 to + 0x2918). So the game keeps
// its 7 interactive rows (the window of avatar_hair_cats), and the layout the game loads for the list comes with a pane
// mc_List08 and two 8-row layouts: lay06 (rows 1 to 7 in place, mc_List08 below them) and lay07 (mc_List08 on top, rows
// 1 to 7 one row down), added by runtime/creator_layout.c as the game reads the file. After the widget's own layout call (main+0x5ad99c, which plays lay05 for 7 rows) this plays
// lay06 or lay07 by the window, and the game's row drawer (main+0x5ad610) draws the item the window leaves out into
// mc_List08: for that call it is given an item vector with that item at position 7 and, in place of row data 7, row
// data of our own built on mc_List08 the way the widget's init builds its rows (main+0x5ad2d0). When the file is the
// game's own (the copy could not be made, or a mod replaces the layout) nothing changes: there is no mc_List08, and the
// list keeps its scroll bar.
#define F_PANE_FIND   0x700055f050ull   // (handle, name; x8 = out handle): a pane or part by name
#define F_PANE_CHILD  0x700055f1bcull   // (handle, name): a child node
#define F_HANDLE_MAKE 0x700055ee9cull   // (out handle, node, 0, 0)
#define F_HANDLE_DROP 0x700055f03cull   // (handle)
#define F_PLAY_LABEL  0x700055f8d4ull   // (layout handle, name): play a frame label
#define F_ROW_INIT    0x70005a82d0ull   // (row data, part handle)
#define F_ROW_DRAW    0x70005ad610ull   // (widget, row, cursor row)
#define S_ROW_CHILD   0x70017e70e1ull   // the names main+0x5ad2d0 looks the row's parts up by
#define S_ROW_PART    0x70017d5f62ull
static uint64_t row8_mem;      // guest scratch: names, handles, the item vector and the row data
static uint64_t row8_widget;   // the widget the row data was built for (0: none)
static int row8_on = -1;       // the layout has lay06 (decided at the first try)

static void row8_name(uint64_t at, const char *s) {   // a fixed string as main+0x5ad99c builds them: characters, then the length at +0x80
    size_t n = strlen(s);
    for (size_t i = 0; i <= n; i++) ST8(at + i, (uint8_t)s[i]);
    ST32(at + 0x80, (uint32_t)n);
}

static void row8_free(Cpu *c) {
    if (!row8_widget) return;
    uint64_t rd = row8_mem + 0x400;
    if (LD64(rd + 0x88)) rt_call(c, LD64(LD64(rd)), 1, rd);   // the row data's destructor, as the widget's own (main+0x5ad3f0) calls it
    ST64(rd + 0x88, 0);
    row8_widget = 0;
}

static int row8_build(Cpu *c, uint64_t w) {
    uint64_t name = row8_mem, h1 = row8_mem + 0x100, h2 = row8_mem + 0x110, h3 = row8_mem + 0x120, rd = row8_mem + 0x400;
    for (int i = 0; i < 0x30; i += 8) ST64(h1 + i, 0);
    row8_name(name, "mc_List08");
    c->x[8] = h1;
    rt_call(c, F_PANE_FIND, 2, w + 0x4c0, name);
    uint64_t node = rt_call(c, F_PANE_CHILD, 2, h1, S_ROW_CHILD);
    rt_call(c, F_HANDLE_MAKE, 4, h2, node, (uint64_t)0, (uint64_t)0);   // rt_call reads every argument as 64 bits: a plain int 0 leaves the upper half of its stack slot undefined, which reached the game as 0x100000000 and crashed it
    int ok = 0;
    if (LD64(h2)) {   // a handle is {node, id}: no node, no part
        c->x[8] = h3;
        rt_call(c, F_PANE_FIND, 2, h2, S_ROW_PART);
        if (LD64(h3)) {
            for (int i = 0; i < 0x90; i += 8) ST64(rd + i, 0);
            rt_call(c, F_ROW_INIT, 2, rd, h3);
            ST64(rd + 0x88, rd);
            ok = 1;
        }
        rt_call(c, F_HANDLE_DROP, 1, h3);
    }
    rt_call(c, F_HANDLE_DROP, 1, h2);
    rt_call(c, F_HANDLE_DROP, 1, h1);
    rt_log("avatar hair: row data for mc_List08 %s", ok ? "built" : "not built (the layout has no 8th row: see the creator layout line)");
    return ok;
}

// After main+0x5ad99c returns to the hair tab's builder (ui in x27).
void avatar_hair_listlay(Cpu *c, uint64_t ui) {
    if (!virt_active || row8_on == 0) return;
    uint64_t w = LD64(ui + 0x2918);
    if (!w) return;
    if (!row8_mem) {
        void *g = mem_kernel_alloc(0x800, 16);
        if (!g) { row8_on = 0; return; }
        memset(g, 0, 0x800);
        row8_mem = (uint64_t)(uintptr_t)g;
    }
    uint64_t saved[31], lr = c->x[30];
    memcpy(saved, c->x, sizeof saved);
    if (row8_widget && row8_widget != w) row8_free(c);
    if (!row8_widget) {
        if (row8_build(c, w)) row8_widget = w;
        else row8_on = 0;
    }
    if (row8_widget) {
        // the label: lay06 with the window on rows 1 to 7, lay07 with it on rows 2 to 8
        row8_name(row8_mem + 0x200, virt_off ? "lay07" : "lay06");
        rt_call(c, F_PLAY_LABEL, 2, w + 0x4c0, row8_mem + 0x200);
        if (row8_on < 0) { row8_on = 1; rt_log("avatar hair: the category list shows 8 rows"); }
        // the spare row: the drawer reads item 7 from the vector and row data 7's pointer at widget + 0x948
        uint64_t items = row8_mem + 0x500;
        uint64_t b = LD64(w + 0x498);
        for (uint32_t i = 0; i < 7 * CAT_BYTES; i += 4) ST32(items + i, LD32(b + i));
        for (uint32_t k = 0; k < CAT_BYTES; k++) ST8(items + 7 * CAT_BYTES + k, virt_spare[k]);
        uint64_t keep_b = b, keep_slot = LD64(w + 0x948);
        ST64(w + 0x498, items);
        ST64(w + 0x948, row8_mem + 0x400);
        rt_call(c, F_ROW_DRAW, 3, w, (uint64_t)7, (uint64_t)0xff);
        ST64(w + 0x948, keep_slot);
        ST64(w + 0x498, keep_b);
    }
    memcpy(c->x, saved, sizeof saved);
    c->x[30] = lr;
}

// Entry of the widget's destructor (main+0x5ad3f0, widget in x0): our row data goes with it.
void avatar_hair_listfree(Cpu *c) {
    if (!row8_widget || c->x[0] != row8_widget) return;
    uint64_t saved[31], lr = c->x[30];
    memcpy(saved, c->x, sizeof saved);
    row8_free(c);
    memcpy(c->x, saved, sizeof saved);
    c->x[30] = lr;
}

int avatar_hair_row8(void) { return row8_on == 1 && virt_active; }   // the overlay scroll bar is not needed

// Entry of the text setter that takes a text table and a message id (x0 the text pane, x1 the descriptor with the id in its low 16 bits at +8). The category
// list's widget calls it for every row's label (return address main+0x5ad6a0); for the Modify item, which carries MODIFY_MESSAGE, our own text is
// set through the game's raw-text setter (main+0x91720c), so the font, size and colour are the game's.
#define F_SET_RAW_TEXT 0x700091720cull
static volatile int hooks_seen;   // the text setter's hook ran: this build was lifted with the creator hooks
int avatar_hair_layout_wanted(void) { return hooks_seen && modify_on(); }

int avatar_hair_text(Cpu *c) {
    if (!hooks_seen) hooks_seen = 1;
    if (!cur_ui || !hair_tab_active()) return 0;
    if (c->x[30] != 0x70005ad6a0ull || LD16(c->x[1] + 8) != MODIFY_MESSAGE) return 0;
    if (!modify_text_guest) {
        void *g = mem_kernel_alloc(sizeof modify_label + 8, 16);
        if (!g) return 0;
        memcpy(g, modify_label, sizeof modify_label);
        modify_text_guest = (uint64_t)(uintptr_t)g;
    }
    uint64_t saved[19], lr = c->x[30];
    memcpy(saved, c->x, sizeof saved);
    rt_call(c, F_SET_RAW_TEXT, 2, saved[0], modify_text_guest);
    memcpy(c->x, saved, sizeof saved);
    c->x[30] = lr;
    return 1;
}

static int modify_has_row(void) {   // the category list has a Modify row
    if (!cur_ui) return 0;
    uint64_t w = LD64(cur_ui + 0x2918);
    if (!w) return 0;
    uint64_t b = LD64(w + 0x498), e = LD64(w + 0x4a0);
    return e > b + CAT_BYTES - 1 && LD16(e - CAT_BYTES + 0xa) == KIND_MODIFY;
}
static int modify_cursor(void) {   // the category cursor is on the Modify row
    if (!hair_tab_active()) return 0;
    uint64_t w = LD64(cur_ui + 0x2918);
    if (!w) return 0;
    uint64_t b = LD64(w + 0x498), e = LD64(w + 0x4a0);
    uint32_t idx = LD32(cur_ui + 0x708);
    return e > b && (uint64_t)idx * CAT_BYTES + CAT_BYTES <= e - b && LD16(b + (uint64_t)idx * CAT_BYTES + 0xa) == KIND_MODIFY;
}

// The window's rows: every part the hair under the cursor has, each with its five values, in one list the player walks with Up and Down.
static volatile int mod_idx;   // the selected row of that list
static const double mod_lo[MP_N] = {-0.5, -0.15, -0.15, -0.15, -180.0};   // what the player's change of a row may reach (the scale is a change of the factor: x0.5 to x1.5; 15 cm each way; 180 degrees each way: the whole turn)
static const double mod_hi[MP_N] = {0.5, 0.15, 0.15, 0.15, 180.0};
static const double sl_lo[MP_N] = {0.5, -0.15, -0.15, -0.15, -180.0};   // the ends of the slider drawn for a row's total value
static const double sl_hi[MP_N] = {1.5, 0.15, 0.15, 0.15, 180.0};
// Modify edits a facial-hair style (runtime/avatar_beard.c, "the fit") instead of the hair while the last thing the player picked is a Mustache or a Beard style:
// the window then has one part with the same five values, kept by avatar_beard.c. The choice is made when the window opens and stays until it closes.
static volatile int bmod_latched;
static int bmod_now(void) { return mod_open ? bmod_latched : avatar_beard_fit_target() != 0; }
static double *mv(int g, int k) {   // the value k of part g of whatever Modify edits now
    static double none[MP_N];
    if (!bmod_now()) return &mod_v[g][k];
    double *b = avatar_beard_fit_values();
    return b ? b + k : &none[k];
}
static int mod_parts(int *vis) {
    int n = 0;
    if (bmod_now()) { vis[0] = MG_ALL; return 1; }
    for (int g = 0; g < MG_N; g++)
        if (g == MG_ALL || g == MG_CAP || !mod_seen || (mod_seen & (1u << g))) vis[n++] = g;
    return n;
}
static void mod_select(int idx) {
    int vis[MG_N], n = mod_parts(vis);
    idx = (idx % (n * MP_N) + n * MP_N) % (n * MP_N);
    mod_idx = idx;
    mod_grp = vis[idx / MP_N];
    mod_row = idx % MP_N;
}

static uint32_t last_style_row;   // the hairstyle of the grid's cursor the last time the Style category was open (the grid is empty while Modify is)
static uint32_t modify_row(void) {
    if (style_open()) {
        uint32_t idx = cur_grid ? LD32(cur_grid + 0xc) : 0;
        last_style_row = idx < grid_n ? grid_order[idx] : 0;
    }
    return last_style_row;
}

static int modify_via_minus;      // the window was opened with Minus (a face whose category list is full): it is independent of the category cursor
static int modify_wait_release;   // after a close the game still shows its grid focus for a moment: not a new A

static void modify_close(void) {
    mod_open = 0;
    modify_wait_release = 1;
    snd_req = 2;                    // B is ours while the window is open: the game's back sound
    input_block_view(0);
    input_block(0);
    if (!modify_via_minus && grid_focus()) focus_req = 1;   // the game took A into its (empty) grid: the UI update hands the focus back to the category list (an injected B did not reach the game)
    modify_via_minus = 0;
}

// The window opens when the game takes A on the Modify row (its grid then has the focus, empty) or when A is pressed on the row; while it is open the
// game's input is blocked, except that the right stick still turns the character. Up and Down walk the rows, Left and Right change the value (held:
// repeating; ZL fine, ZR coarse), L and R jump to the previous or next part, Y sets the row back, X all rows, B closes.
static void modify_input(uint64_t rb, uint64_t md) {
    static int hold;
    static uint64_t dlg_ns;   // the last time the "Discard current edits" dialog was up
    if (dialog_up()) dlg_ns = plat_now_ns();
    int dlg_recent = dlg_ns && plat_now_ns() - dlg_ns < 300000000ull;   // the A that answers the dialog (Cancel, or Return to Base Selection) is the game's: it must not also open the window on the Modify row under it, even when the game closes the dialog before this thread sees the press
    if (!mod_open) {
        if (modify_wait_release) { if (!grid_focus()) modify_wait_release = 0; else return; }
        int minus = (md & MB_MINUS) && hair_tab_active() && (!modify_has_row() || virt_active) && !dlg_recent;   // when the Modify row is not on screen too
        if (minus || (modify_cursor() && (grid_focus() || ((md & B_A) && !dlg_recent)))) {
            modify_via_minus = minus;
            mod_open = 1; hold = 0;
            bmod_latched = avatar_beard_fit_target() != 0;
            snd_check = tick_count + 4;   // the game plays its own sound when it takes the A press; if it has not by then, ours does
            input_block(1); input_block_view(1);
            mod_select(mod_idx);
            if (test_key("XCX_HAIR_TRACE")) { int vis[MG_N]; rt_log("avatar hair: the Modify window opened on the hairstyle under the cursor (key %u, %d parts)", mod_cur_key, mod_parts(vis)); }
        }
        return;
    }
    if ((!modify_via_minus && !modify_cursor()) || !hair_tab_active()) { mod_open = 0; modify_via_minus = 0; input_block_view(0); input_block(0); return; }
    if (md & (MB_B | (modify_via_minus ? MB_MINUS : 0))) { modify_close(); return; }
    int changed = 0;
    if (md & (B_L | B_R)) {   // the first row of the previous or next part
        int vis[MG_N], n = mod_parts(vis), at = mod_idx / MP_N;
        mod_select(((md & B_R) ? (at + 1) % n : (at + n - 1) % n) * MP_N);
    }
    {   // Up and Down walk the rows, held: repeating like Left and Right
        static int vhold;
        int vd = ((rb & MB_DOWN) ? 1 : 0) - ((rb & MB_UP) ? 1 : 0);
        if (vd && (vhold == 0 || (vhold > 18 && (vhold - 18) % 3 == 0))) mod_select(mod_idx + vd);
        vhold = vd ? vhold + 1 : 0;
    }
    if ((md & B_Y_BIT) && *mv(mod_grp, mod_row) != 0.0) { *mv(mod_grp, mod_row) = 0.0; changed = 1; }   // a reset of what is already at its start changes nothing (no new round of decisions for the bones)
    if (md & MB_X) {
        if (bmod_now()) { for (int k = 0; k < MP_N; k++) { if (*mv(0, k) != 0.0) changed = 1; *mv(0, k) = 0.0; } }
        else { for (size_t q = 0; q < sizeof mod_v / sizeof(double); q++) if (((double *)mod_v)[q] != 0.0) changed = 1; memset(mod_v, 0, sizeof mod_v); }
    }
    int dir = ((rb & B_RIGHT) ? 1 : 0) - ((rb & B_LEFT) ? 1 : 0);
    if (dir && (hold == 0 || (hold > 18 && (hold - 18) % 4 == 0))) {
        static const double step[MP_N] = {0.01, 0.002, 0.002, 0.002, 1.0};
        double k = ((rb & MB_ZL) ? 0.2 : (rb & MB_ZR) ? 5.0 : 1.0) * (hold > 100 ? 4.0 : hold > 50 ? 2.0 : 1.0), v = *mv(mod_grp, mod_row) + dir * step[mod_row] * k;
        v = (double)(long)(v * 10000.0 + (v < 0 ? -0.5 : 0.5)) / 10000.0;
        if (v < mod_lo[mod_row]) v = mod_lo[mod_row];
        if (v > mod_hi[mod_row]) v = mod_hi[mod_row];
        if (v != *mv(mod_grp, mod_row)) snd_req = 3;   // the slider's sound, only for a step that moved it
        *mv(mod_grp, mod_row) = v;
        changed = 1;
        if (test_key("XCX_HAIR_TRACE")) rt_log("avatar hair: Modify part %d row %d is now %.4f (hairstyle key %u)", mod_grp, mod_row, v, mod_cur_key);
    }
    hold = dir ? hold + 1 : 0;
    if (changed && bmod_now()) avatar_beard_fit_changed();
    else if (changed) { modify_any_update(); ib_gen++; }
}

static void driver_fn(void *arg) {
    (void)arg;
    uint64_t prev = 0, mprev = 0;
    int parked = 0;
    for (;;) {
        plat_sleep_ms(16);
        if (!ui_live()) {   // the creator is not on screen: give back the input if the window was open, and wait without polling
            if (mod_open) { mod_open = 0; modify_via_minus = 0; input_block_view(0); input_block(0); rt_log("avatar hair: the creator closed with the Modify window open; input given back"); }
            plat_sleep_ms(200);
            parked = 1;
            continue;
        }
        if (parked) {   // back: buttons already held (the A of a box, a Y) are not new presses
            uint64_t rb; int32_t lx, ly, rx, ry;
            input_poll_ui(&rb, &lx, &ly, &rx, &ry);
            mprev = rb; prev = input_last_buttons(); parked = 0;
            continue;
        }
        {
            uint64_t rb; int32_t lx, ly, rx, ry;
            input_poll_ui(&rb, &lx, &ly, &rx, &ry);
            // the left stick (WASD on the keyboard) moves the creator's lists and sliders as the d-pad does (keys 1 to 4 on the keyboard): both steer the Modify window
            if (lx < -16000) rb |= B_LEFT;
            if (lx > 16000) rb |= B_RIGHT;
            if (ly > 16000) rb |= MB_UP;
            if (ly < -16000) rb |= MB_DOWN;
            uint64_t md = rb & ~mprev;
            mprev = rb;
            if (dialog_hide) { if ((md & (B_A | MB_B)) || !hair_tab_active()) dialog_hide = 0; }
            else if ((md & MB_B) && !mod_open && !modify_wait_release && hair_tab_active() && !grid_focus() && cur_face <= 13) dialog_hide = 1;
            if (md & MB_DOWN) dn_edge = tick_count + 1;
            if (md & MB_UP) up_edge = tick_count + 1;
            if ((md & B_A) && !mod_open && style_open() && grid_focus()) avatar_beard_fit_to_hair();   // a hairstyle was picked: Modify edits the hair again
            if (modify_on() && cur_ui && cur_face <= 13) modify_input(rb, md);
            {   // another hairstyle under the cursor: its parts are known again once its bones are decided
                uint32_t idx = cur_grid ? LD32(cur_grid + 0xc) : 0;
                uint32_t key = (idx < grid_n ? grid_order[idx] : 0) * 2u + (cur_face >= 7 ? 1u : 0u);   // the hairstyle under the cursor (its row) and the wearer's gender
                if (style_open() && key != mod_last_key) { mod_seen = 0; mod_switch(key); sw_gen++; mod_last_key = key; }   // a hairstyle already loaded is decided again, so its parts are known again; the one that was left keeps its values while it fades out   // not while Modify is open: its grid is empty, the hairstyle stays the same
            }
            if (mod_open) { prev = input_last_buttons(); continue; }
        }
        prev = input_last_buttons();
    }
}


static void driver_start(void) {
    static int started;
    if (started || custom) return;
    started = 1;
    driver_on = 1;
    plat_thread_spawn(driver_fn, NULL, "avatar hair input", 1 << 20);
}

// ---- fit of a part to the wearer's skeleton ----------------------------------------------------------------------------------------------------
// A part (hair) is skinned as pose(wearer bone) * inverseBind(part). The inverse bind comes from the part's own model file, made for the
// skeleton of one gender, so a hair of the other gender sits where that skeleton's hair bones are, not where the wearer's are. The per-frame pose
// feed (main+0x3177a0) hands each skin bone's pose matrix to the part (stack, sp+0x80, four columns of four floats); the hook after its last
// store multiplies the pose by F = inverseBind(wearer's own bind pose) * inverse(inverseBind(part)), so the palette becomes
// pose * inverseBind(wearer). F is the identity when the part was made for the wearer's skeleton.
// XCX_HAIR_FIT=log writes what the hook sees, XCX_HAIR_FIT=1 applies it.
typedef struct { double m[4][4]; } M4;

static float gf(uint64_t a) { uint32_t v = LD32(a); float f; memcpy(&f, &v, 4); return f; }
static void sf(uint64_t a, float f) { uint32_t v; memcpy(&v, &f, 4); ST32(a, v); }
static M4 m4_from_mem(uint64_t a) {   // four columns of four floats, translation in the last column
    M4 r;
    for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) r.m[i][j] = gf(a + 16 * j + 4 * i);
    return r;
}
static M4 m4_mul(M4 a, M4 b) {
    M4 r;
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { double s = 0; for (int k = 0; k < 4; k++) s += a.m[i][k] * b.m[k][j]; r.m[i][j] = s; }
    return r;
}
static M4 m4_inv(M4 a) {   // affine inverse
    double (*m)[4] = a.m;
    double c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2], c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    double det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    M4 r = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
    if (det > -1e-12 && det < 1e-12) return r;
    double d = 1.0 / det;
    r.m[0][0] = c00 * d; r.m[1][0] = c01 * d; r.m[2][0] = c02 * d;
    r.m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * d; r.m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * d; r.m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * d;
    r.m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * d; r.m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * d; r.m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * d;
    for (int i = 0; i < 3; i++) r.m[i][3] = -(r.m[i][0] * m[0][3] + r.m[i][1] * m[1][3] + r.m[i][2] * m[2][3]);
    return r;
}

typedef struct { uint64_t rig; int n; M4 *w; uint32_t *h; double head_y; int fresh; } RigW;   // fresh: built since avatar_hair_pose last looked
static RigW rigs[16];
static int n_rigs;

// Bind-pose world matrices of a skeleton file (header: BC, bone count at +0x58, parent table offset at +0x50, names at +0x60, local transforms at +0x70 (0x120 or 0x130
// by file) as position, quaternion, scale in 48 bytes). Cached by address and checked by size, so a reused address is read again.
static RigW *rig_world(uint64_t rig) {
    int n = (int)LD32(rig + 0x58);
    if (n <= 0 || n > 400) return NULL;
    for (int k = 0; k < n_rigs; k++) if (rigs[k].rig == rig && rigs[k].n == n) return &rigs[k];
    RigW *r = n_rigs < 16 ? &rigs[n_rigs++] : &rigs[15];
    free(r->w); free(r->h);
    r->w = calloc((size_t)n, sizeof(M4));
    r->h = calloc((size_t)n, sizeof(uint32_t));
    r->head_y = 0;
    r->rig = rig; r->n = n;
    uint32_t poff = LD32(rig + 0x50);
    int8_t *done = calloc((size_t)n, 1);
    for (int pass = 0; pass < n; pass++) {
        int left = 0;
        for (int i = 0; i < n; i++) {
            if (done[i]) continue;
            int p = (int16_t)LD16(rig + poff + 2 * (uint64_t)i);
            if (p >= n || (p >= 0 && !done[p])) { left++; continue; }
            uint64_t l = rig + LD32(rig + 0x70) + 48 * (uint64_t)i;
            double q[4] = {gf(l + 16), gf(l + 20), gf(l + 24), gf(l + 28)}, s[3] = {gf(l + 32), gf(l + 36), gf(l + 40)};
            double x = q[0], y = q[1], z = q[2], w = q[3];
            M4 m = {{{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), gf(l)},
                     {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), gf(l + 4)},
                     {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y), gf(l + 8)}, {0, 0, 0, 1}}};
            for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) m.m[a][b] *= s[b];
            r->w[i] = p < 0 ? m : m4_mul(r->w[p], m);
            done[i] = 1;
        }
        if (!left) break;
    }
    free(done);
    uint32_t noff = LD32(rig + 0x60);   // names: 16-byte entries whose first word is the file offset of the string
    for (int i = 0; i < n; i++) {
        uint32_t so = LD32(rig + noff + 16 * (uint64_t)i), hh = 2166136261u;
        char nm[24] = {0};
        for (int k = 0; k < 23 && so < 0x100000; k++) { uint8_t ch = (uint8_t)LD8(rig + so + (uint64_t)k); if (!ch) break; nm[k] = (char)ch; hh = (hh ^ ch) * 16777619u; }
        r->h[i] = hh;
        if (!strcmp(nm, "JU_head")) r->head_y = r->w[i].m[1][3];
    }
    r->fresh = 1;
    return r;
}

static uint32_t fnv_name(uint64_t base, uint32_t off) {
    uint32_t hh = 2166136261u;
    for (int k = 0; k < 23 && off < 0x100000; k++) { uint8_t ch = (uint8_t)LD8(base + off + (uint64_t)k); if (!ch) break; hh = (hh ^ ch) * 16777619u; }
    return hh;
}

static uint32_t fnv_name_of(const char *s) {
    uint32_t hh = 2166136261u;
    for (; *s; s++) hh = (hh ^ (uint8_t)*s) * 16777619u;
    return hh;
}

static RigW *sex_rw[2];   // the latest skeleton seen for a male (head joint at 1.608 m) and a female wearer (1.643 m)
static RigW sex_own[2][6];   // their own copies (rig_world's cache is reused by every skeleton the game loads, a long session overwrote the wearer's)
static int sex_next[2];

// Keep a private copy of the creator's male or female skeleton; a copy is made only when its content differs from the one in use, and copies
// are never freed because the palette builder may be reading one on another thread.
static void keep_sex_rig(int k, RigW *rw) {
    RigW *cur = sex_rw[k];
    if (cur && cur->n == rw->n && !memcmp(cur->w, rw->w, (size_t)rw->n * sizeof(M4)) && !memcmp(cur->h, rw->h, (size_t)rw->n * sizeof(uint32_t))) return;
    if (sex_next[k] >= 6) return;   // a session that keeps loading different skeletons of this size keeps the last copy
    RigW *c = &sex_own[k][sex_next[k]++];
    c->rig = rw->rig; c->n = rw->n; c->head_y = rw->head_y;
    c->w = malloc((size_t)rw->n * sizeof(M4)); c->h = malloc((size_t)rw->n * sizeof(uint32_t));
    memcpy(c->w, rw->w, (size_t)rw->n * sizeof(M4)); memcpy(c->h, rw->h, (size_t)rw->n * sizeof(uint32_t));
    __atomic_store_n(&sex_rw[k], c, __ATOMIC_RELEASE);
    rt_log("avatar fit: %s wearer skeleton kept (%d bones, head joint %.3f m, copy %d)", k ? "female" : "male", c->n, c->head_y, sex_next[k]);
}

// Entry of the skinning's per-bone step: keeps the skeleton file of the creator's male and female wearers (avatar_hair_ibind compares a hair's bind with it).
void avatar_hair_pose(uint64_t wrap, uint64_t chr) {
    static int mode = -1;
    if (mode < 0) { const char *v = cfg_get("XCX_HAIR_FIT"); mode = !v || strcmp(v, "0"); }   // on unless XCX_HAIR_FIT=0
    if (!mode) return;
    uint64_t self = LD64(wrap);   // not gated on creator_up: the wearer's skeleton is skinned before the creator's list is built, and keeping a copy changes nothing in the game
    uint64_t data = self ? LD64(self + 0x40) : 0;
    if (!data || LD32(data) != 0x4d584d44) return;
    uint64_t cand[3] = {LD64(chr + 0x300), LD64(chr + 0x2f8), LD64(LD64(chr + 0x28) + 8)}, rig = 0;
    for (int k = 0; k < 3; k++) if (cand[k] && LD16(cand[k]) == 0x4342) { rig = cand[k]; break; }
    if (!rig) return;
    RigW *rw = rig_world(rig);
    // the creator's male skeleton has its head joint at 1.608 m and the female at 1.643 m; other skeletons of 150 bones (a creature's, a
    // story character's) must not take their place
    // keep_sex_rig compares the cached world matrices, which change only when rig_world builds an entry: look only then, not per bone
    if (rw && rw->n > 100 && rw->fresh) {
        rw->fresh = 0;
        if (rw->head_y > 1.595 && rw->head_y < 1.62) keep_sex_rig(0, rw);
        else if (rw->head_y > 1.635 && rw->head_y < 1.655) keep_sex_rig(1, rw);
    }
}

// The palette builder (main+0x9bc940) multiplies a skin bone's pose by the model's inverse bind matrix, loaded as four 16-byte vectors from the
// bone element (v2, v3, v4, v6 after the loads at main+0x9bca10..0x9bca1c). Hook after the last load: while the creator is open, a matrix that
// differs from the one of the wearer's own skeleton (same bone name, the creator face's gender) is replaced by the wearer's, so a hair made for
// the other gender (or another head) is placed as if it were made for this one. Per bone the answer is cached by element address and checked
// against the file's matrix, so a reused address is decided again. The skin and its bone table are part of the check: a hair loaded at the address of the one before
// it has the same bind for the scalp cap's bone (all the female hairs share it), and kept the values of the hairstyle that was left.
typedef struct { uint64_t elem, self, tbl; RigW *rw; float orig[16]; float fix[16]; uint8_t state, fld; uint32_t gen; uint32_t key, sgen; } IbCache;   // state 1 keep, 2 replace; fld: decided for the player's model in the field
static IbCache ibc[8192];

// A transform of the model about a pivot: scale, then a tilt about the left/right axis (degrees), then a shift (metres), as the matrix of an affine map.
static M4 m4_about(double s, double tilt_deg, const double pv[3], double dx, double dy, double dz) {
    double th = tilt_deg * 3.14159265358979 / 180.0, cs = cos(th), sn = sin(th);
    double R[3][3] = {{1, 0, 0}, {0, cs, -sn}, {0, sn, cs}};
    M4 T = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
    for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) T.m[a][b] = s * R[a][b];
    double d3[3] = {dx, dy, dz};
    for (int a = 0; a < 3; a++) T.m[a][3] = pv[a] - (T.m[a][0] * pv[0] + T.m[a][1] * pv[1] + T.m[a][2] * pv[2]) + d3[a];
    return T;
}
#define HEAD_CENTER_UP 0.10   // the middle of the skull lies about this far above the head joint (the joint sits at the base of the head)

// The root of a strand part in a hair model: the highest of the bind positions of its bones (a strand hangs down from where it is rooted). The part of a bone is decided
// as in avatar_hair_ibind: the head joint is the scalp cap, DJ_hair + F, S, T the front, sides and tails, any other DJ_hair... the rest. 1 when the part has a bone.
static int group_root(uint64_t tbl, int mg, double out[3]) {
    uint32_t hj = fnv_name_of("JU_head");
    double best = -1e9;
    int found = 0;
    for (int k = 0; k < 80; k++) {
        uint64_t el = tbl + 0xb8ull * (uint64_t)k;
        uint32_t off = LD32(el);
        if (!off || off > 0x8000) break;
        char bn[12] = {0};
        for (int i = 0; i < 10; i++) { uint8_t ch = (uint8_t)LD8(tbl + off + (uint64_t)i); if (!ch) break; bn[i] = (char)ch; }
        int g = fnv_name(tbl, off) == hj ? MG_CAP : !strncmp(bn, "DJ_hair", 7) ? (bn[7] == 'F' ? MG_FRONT : bn[7] == 'S' ? MG_SIDE : bn[7] == 'T' ? MG_TAIL : MG_REST) : -1;
        if (g != mg || (g == MG_REST && !bn[7])) continue;
        M4 b = m4_inv(m4_from_mem(el + 0x38));
        if (b.m[1][3] > best) { best = b.m[1][3]; out[0] = b.m[0][3]; out[1] = b.m[1][3]; out[2] = b.m[2][3]; found = 1; }
    }
    return found;
}

// A model is a hair when its element table has bones named DJ_hair... and none named FC_... (a head lists both); only hairs are fitted.
static int is_hair_model(uint64_t tbl) {   // not remembered: the game reuses a model's address for the next model
    int hair = 0, face = 0;
    for (int k = 0; k < 80; k++) {
        uint32_t off = LD32(tbl + 0xb8ull * (uint64_t)k);
        if (!off || off > 0x8000) break;
        char nm[8] = {0};
        for (int i = 0; i < 7; i++) nm[i] = (char)LD8(tbl + off + (uint64_t)i);
        if (!strcmp(nm, "DJ_hair")) hair = 1;
        if (!strncmp(nm, "FC_face", 7)) face = 1;   // a head model lists the hair bones too, but also the face bones; a hair with bangs lists a few (FC_bw.., FC_nose, FC_jaw) and is still a hair
    }
    return hair && !face;
}

// Whether a hair is cut for the other gender than its wearer's: one of its bones that the wearer's skeleton has sits at another height
// there (the hair bones 5 cm, the head joint 3.5 cm; hairs of one gender on another head of it differ by about 1 cm).
static int other_gender_hair(uint64_t tbl, RigW *wr) {
    int cross = 0, nm = 0, nfar = 0, head_far = 0;
    for (int k = 0; k < 80; k++) {
        uint64_t el = tbl + 0xb8ull * (uint64_t)k;
        uint32_t off = LD32(el);
        if (!off || off > 0x8000) break;
        char name[24] = {0};
        for (int i = 0; i < 23; i++) { uint8_t ch = (uint8_t)LD8(tbl + off + (uint64_t)i); if (!ch) break; name[i] = (char)ch; }
        if (strncmp(name, "DJ_hair", 7) && strcmp(name, "JU_head")) continue;   // only the hair bones and the head joint tell the gender
        uint32_t h = fnv_name(tbl, off);
        for (int i = 0; i < wr->n; i++) {
            if (wr->h[i] != h) continue;
            double d = m4_inv(m4_from_mem(el + 0x38)).m[1][3] - wr->w[i].m[1][3];
            nm++;
            if ((d > 0.025 && d < 0.2) || (d < -0.025 && d > -0.2)) { nfar++; if (!strcmp(name, "JU_head")) head_far = 1; }
            break;
        }
    }
    // The hair bones of a hair cut for the other gender all sit about 5 cm off the wearer's (and the head joint 3.5 cm), so it is the head joint or most of the bones that
    // tell. One far bone is not enough: a long ponytail's own tail bones can sit further from the shared skeleton's than that, in a hair made for this very head.
    cross = head_far || (nm > 0 && nfar * 2 > nm);
    return cross;
}

// The hairstyle under the grid's cursor is the other gender's (the list's second part): a hair cut for the other gender is fitted whatever the shape test
// says, because the preview's binds of such a hair are already the wearer's.
static int cursor_other_gender(void) {
    if (cur_face > 13 || !cur_grid) return 0;
    uint32_t idx = LD32(cur_grid + 0xc);
    return idx < grid_n && row_group(cur_face, grid_order[idx]) == 1;
}

// Female hairs of the faces 12 and 13 (rows 98 to 113) are cut for a skull that the other female faces do not have: worn on another female
// face their scalp cap leaves a bare patch on the crown. A scale of 1.1 and a lift of 1 cm about the head joint covers it (the same values as
// a female hair on a male head). Decided from the hairstyle under the grid's cursor.
static int cap_fix_wanted(void) {
    if (cur_face < 7 || cur_face > 13 || !cur_grid) return 0;
    uint32_t idx = LD32(cur_grid + 0xc);
    if (idx >= grid_n) return 0;
    int nf = native_face(grid_order[idx]);
    return (nf == 12 || nf == 13) && cur_face != 12 && cur_face != 13;
}

// The Modify window for the host overlay (runtime/ui/menu.cpp): lines of "label\tvalue", a part's name as a line starting with '#', the buttons
// that work as lines starting with '@' (the last ones). Returns the number of lines, 0 when the window is not shown: it shows while the category cursor is
// on the Modify row. *open 1 when the player is inside it; *sel the selected line (-1 when none).
int avatar_hair_modify_ui(char lines[48][72], int *open, int *sel) {
    if (!driver_on || !modify_on() || !cur_ui || !hair_tab_active() || cur_face > 13) return 0;
    int op = mod_open;
    if (!op && !modify_cursor()) return 0;
    *open = op; *sel = -1;
    int vis[MG_N], nv = mod_parts(vis), n = 0, bm = bmod_now();
    for (int i = 0; i < nv && n + 7 <= 44; i++) {
        int g = vis[i];
        double e[5];
        char title[40];
        if (bm) {   // a facial-hair style: its own values, as they are (the scale as a factor)
            double *b = avatar_beard_fit_values();
            for (int k = 0; k < MP_N; k++) e[k] = b ? b[k] : 0.0;
            e[0] += 1.0;
            avatar_beard_fit_title(title, sizeof title);
        } else { mod_eff(g, e); snprintf(title, sizeof title, "%s", mg_name[g]); }
        snprintf(lines[n++], 72, "#%s", title);
        if (op && i * MP_N + 0 <= mod_idx && mod_idx < (i + 1) * MP_N) *sel = n + mod_idx % MP_N;
        // "label\tvalue\tposition": the position is where the value lies between the ends of its slider (0 to 1)
#define SLIDER_POS(k) ((e[k] - sl_lo[k]) / (sl_hi[k] - sl_lo[k]))
        snprintf(lines[n++], 72, "%s\tx%.3f\t%.4f", mp_name[0], e[0], SLIDER_POS(0));
        for (int k = 1; k < 4; k++) snprintf(lines[n++], 72, "%s\t%+.1f cm\t%.4f", mp_name[k], e[k] * 100, SLIDER_POS(k));
        snprintf(lines[n++], 72, "%s\t%+.0f deg\t%.4f", mp_name[4], e[4], SLIDER_POS(4));
#undef SLIDER_POS
    }
    if (op) {
        snprintf(lines[n++], 72, "@%d=row;%d=change;%d+%d=part", SYM_CRSUD, SYM_CRSLR, SYM_L, SYM_R);
        snprintf(lines[n++], 72, "@%d=fine;%d=coarse;%d=reset", SYM_ZL, SYM_ZR, SYM_Y);
        snprintf(lines[n++], 72, "@%d=reset all;%d=back", SYM_X, SYM_B);
    }   // (no prompt while the cursor is on the row: A to go in is implied)
    return n;
}

int avatar_hair_modify_open(void) { return mod_open; }

// The category list's scroll bar (runtime/ui/menu.cpp draws it like the grid's): shown while the list is windowed. *pos and *len are fractions of the track.
int avatar_hair_listbar(float *pos, float *len) {
    if (!driver_on || !modify_on() || !cur_ui || !virt_active || !hair_tab_active() || cur_face > 13) return 0;
    if (avatar_hair_row8()) return 0;   // all 8 rows are shown: no scroll bar
    *pos = (float)virt_off / 8.0f;
    *len = 7.0f / 8.0f;
    return 1;
}

// Whether the guest range is committed and readable: the field's skins include models the game is building or freeing, whose bone tables may point at memory that is gone.
static int mem_ok(uint64_t a, uint64_t n) {
    uint64_t end;
    int st = plat_mem_state(a, a + n, &end);
    return (st == PLAT_PROT_RW || st == PLAT_PROT_READ) && end >= a + n;
}
// A bone table (elements of 0xb8 bytes, the first word the file offset of the bone's name) whose elements and names can all be read.
static int bone_table_ok(uint64_t tbl, uint64_t elem) {
    if (!tbl || !mem_ok(tbl, 0xb8)) return 0;
    uint32_t eo = LD32(elem);
    if (!mem_ok(elem, 4) || eo > 0x8000 || !mem_ok(tbl + eo, 24)) return 0;
    for (int k = 0; k < 80; k++) {
        uint64_t el = tbl + 0xb8ull * (uint64_t)k;
        if (!mem_ok(el, 4)) return 0;
        uint32_t off = LD32(el);
        if (!off || off > 0x8000) break;
        if (!mem_ok(tbl + off, 24) || !mem_ok(el, 0xb8)) return 0;
    }
    return 1;
}
void avatar_hair_ibind(Cpu *c, uint64_t self, uint64_t elem) {
    static int mode = -1;
    if (mode < 0) { const char *v = cfg_get("XCX_HAIR_FIT"); mode = !v || strcmp(v, "0"); }   // on unless XCX_HAIR_FIT=0
    if (!mode) return;
    int up = creator_up();
    if (up && (cur_face > 13 || !cur_grid)) return;
    // Not the creator: the player's own avatar in the field (on foot, in a cockpit, in a cutscene) is fitted like the creator's avatar; any other model is left alone.
    // fld: the wearer's skeleton (wr) and gender (fem) come from the player's model instead of the creator's face, and the creator's own state (the page, the cursor's
    // hairstyle, the Modify values) does not apply.
    int fld = !up, fem = fld ? 0 : cur_face >= 7;
    RigW *wr = fld ? NULL : sex_rw[fem];
    if (!fld && !wr) return;
    if (fld) {   // every skin of every model in the field passes here: only the player's own is looked at, and the answer is kept per skin for half a second
        int pf = -1;
        if (!avatar_beard_player_skin(self, &pf)) return;
        fem = pf > 0;
        wr = pf >= 0 ? sex_rw[fem] : NULL;
        if (!wr) return;
    }
    int capfix = fld ? 0 : cap_fix_wanted();
    static int last_capfix;
    if (capfix != last_capfix) { last_capfix = capfix; ib_gen++; }   // the decisions of the bones are cached per bind: decide them again for the next hairstyle
    float now[16];
    memcpy(&now[0], &c->v[2], 16); memcpy(&now[4], &c->v[3], 16); memcpy(&now[8], &c->v[4], 16); memcpy(&now[12], &c->v[6], 16);
    IbCache *e = &ibc[(elem >> 4) & 8191];
    if (e->elem != elem || e->self != self || e->tbl != LD64(self + 0x130) || e->fld != fld || e->rw != wr || (!fld && e->key == mod_cur_key && e->sgen != sw_gen) || e->gen != ib_gen || memcmp(e->orig, now, sizeof now)) {
        e->elem = elem; e->self = self; e->tbl = LD64(self + 0x130); e->rw = wr; e->state = 1; e->gen = ib_gen; e->key = mod_cur_key; e->sgen = sw_gen; e->fld = (uint8_t)fld;   // the key the values belong to: when the cursor leaves this hairstyle its bones keep them
        memcpy(e->orig, now, sizeof now);
        uint64_t tbl = LD64(self + 0x130);
        int hairm = tbl && (!fld || bone_table_ok(tbl, elem)) && is_hair_model(tbl);
        if (hairm && fld && test_key("XCX_BEARD_TRACE")) { static unsigned logs; if (logs++ < 40) rt_log("avatar hair: skin %#llx belongs to the player's model (%s model)", (unsigned long long)self, fem ? "female" : "male"); }
        if (hairm) {
            uint32_t hh = fnv_name(tbl, LD32(elem));
            int w = -1;
            for (int i = 0; i < wr->n; i++) if (wr->h[i] == hh) { w = i; break; }
            M4 og;
            for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) og.m[i][j] = now[4 * j + i];
            M4 fx = og;
            int ok = 0;
            if (w >= 0) {
                fx = m4_inv(wr->w[w]);
                ok = 1;
            } else {
                // a bone the wearer's skeleton does not have: it moves with the head joint, by the offset between the part's and the
                // wearer's head joint (the corrected bind is the part's own bind times the inverse of that offset)
                uint32_t hj = fnv_name_of("JU_head");
                for (int k = 0; k < 80 && !ok; k++) {
                    uint64_t el = tbl + 0xb8ull * (uint64_t)k;
                    uint32_t off = LD32(el);
                    if (!off || off > 0x8000) break;
                    if (fnv_name(tbl, off) != hj) continue;
                    int hw = -1;
                    for (int i = 0; i < wr->n; i++) if (wr->h[i] == hj) { hw = i; break; }
                    if (hw < 0) break;
                    M4 hb = m4_inv(m4_from_mem(el + 0x38));
                    M4 d = m4_mul(wr->w[hw], m4_inv(hb));   // wearer's head joint = d * the part's head joint
                    fx = m4_mul(og, m4_inv(d));
                    ok = 1;
                }
            }
            if (ok) {
                double dev = 0;
                for (int a = 0; a < 3; a++) for (int b = 0; b < 4; b++) { double d = fx.m[a][b] - og.m[a][b]; if (d < 0) d = -d; if (d > dev) dev = d; }
                int tuned = 0;
                {
                    // a hair cut for the other gender (some bone of it sits at another height than in the wearer's skeleton): scale and
                    // lift it about the wearer's head joint, the whole hair alike so that its parts keep together
                    const double *d = capfix ? tune_x : fem ? tune_f : tune_m;
                    double s = d[0], dy = d[1], dz = d[2];
                    int hw2 = -1;
                    uint32_t hj2 = fnv_name_of("JU_head");
                    for (int i = 0; i < wr->n; i++) if (wr->h[i] == hj2) { hw2 = i; break; }
                    if (!capfix && !fem && hh == hj2) { s = tune_cm[0]; dy = tune_cm[1]; dz = tune_cm[2]; }   // the scalp cap of a female hair on a male head: its edge is the ear-shaped notch
                    int root = 0;
                    int mg = -1;   // the Modify part of this bone: the scalp cap, or a strand bone by the letter after DJ_hair
                    {
                        char bn[12] = {0};
                        uint32_t bo = LD32(elem);
                        for (int k = 0; k < 10 && bo < 0x8000; k++) { uint8_t ch = (uint8_t)LD8(tbl + bo + (uint64_t)k); if (!ch) break; bn[k] = (char)ch; }
                        root = !strcmp(bn, "DJ_hair");
                        if (hh == hj2) mg = MG_CAP;
                        else if (!strncmp(bn, "DJ_hair", 7)) mg = bn[7] == 'F' ? MG_FRONT : bn[7] == 'S' ? MG_SIDE : bn[7] == 'T' ? MG_TAIL : MG_REST;
                        if (mg == MG_SIDE) {   // the side locks' bones (DJ_hairSL..., DJ_hairSR...): a male head's ear sits further back than a female hair's cutout
                            if (!capfix && !fem) { s = tune_sm[0]; dy = tune_sm[1]; dz = tune_sm[2]; }
                        }
                    }
                    if (!fld && mg > MG_ALL) { seen_cnt[mg]++; if (root) seen_root++; else seen_acc |= 1u << mg; }   // the bare root bone "DJ_hair" is no strand: it does not make an "Other strands" part
                    // the fit's own tuning is for a hair cut for the other gender; a hair of the wearer's own gender starts from nothing (and takes the player's changes alike)
                    int cross = (!fld && cursor_other_gender()) || capfix || other_gender_hair(tbl, wr);
                    if (!fld) mod_cross = cross;
                    if (!cross) { s = 1.0; dy = dz = 0.0; }
                    // A hair of the wearer's own gender keeps the bind of its own model: its bones were placed by the artists against the hair's own pose (the front bones of a
                    // default hair sit a centimetre off the shared skeleton's, on purpose). Taking the wearer's bind for any bone further than 2 mm off moved the bangs and
                    // tails of every default hair the moment the hair tab opened. Only a hair cut for the other gender is moved onto the wearer's skeleton.
                    if (!cross) { fx = og; dev = 0; }
                    // The fit's own values (s, dy, dz: the cut for the other gender, scaled and lifted about the head joint) and the player's: the whole hair's and the scalp cap's about
                    // the middle of the skull, a strand part's (front, sides, tails, others) about its own root, so that a part grows from where it is rooted instead of flying away
                    // from the head. One transform per level, applied to the bone's bind (v -> part -> whole hair -> fit).
                    double ms = 1.0, mdx = 0.0, mdy = 0.0, mdz = 0.0, mtilt = 0.0, gs = 1.0, gdx = 0.0, gdy = 0.0, gdz = 0.0, gtilt = 0.0;
                    if (!fld && mod_any) {   // the player's changes (Modify): the whole hair's, then the part's
                        ms = 1.0 + mvc(MG_ALL, MP_SCALE); mdx = mvc(MG_ALL, MP_X); mdy = mvc(MG_ALL, MP_Y); mdz = mvc(MG_ALL, MP_Z); mtilt = mvc(MG_ALL, MP_TILT);
                        if (mg == MG_CAP) { ms *= 1.0 + mvc(mg, MP_SCALE); mdx += mvc(mg, MP_X); mdy += mvc(mg, MP_Y); mdz += mvc(mg, MP_Z); mtilt += mvc(mg, MP_TILT); }
                        else if (mg > MG_CAP) { gs = 1.0 + mvc(mg, MP_SCALE); gdx = mvc(mg, MP_X); gdy = mvc(mg, MP_Y); gdz = mvc(mg, MP_Z); gtilt = mvc(mg, MP_TILT); }
                    }
                    int has_g = gs != 1.0 || gdx != 0.0 || gdy != 0.0 || gdz != 0.0 || gtilt != 0.0;
                    int has_m = ms != 1.0 || mdx != 0.0 || mdy != 0.0 || mdz != 0.0 || mtilt != 0.0;
                    if ((s != 1.0 || dy != 0.0 || dz != 0.0 || has_m || has_g) && mg >= 0 && hw2 >= 0) {   // an other-gender hairstyle under the cursor: the preview's binds are already the wearer's, so the shape test cannot see it
                        double hj[3] = {wr->w[hw2].m[0][3], wr->w[hw2].m[1][3], wr->w[hw2].m[2][3]}, hc[3] = {hj[0], hj[1] + HEAD_CENTER_UP, hj[2]};
                        if (s != 1.0 || dy != 0.0 || dz != 0.0) fx = m4_mul(fx, m4_about(s, 0.0, hj, 0.0, dy, dz));
                        if (has_m) fx = m4_mul(fx, m4_about(ms, mtilt, hc, mdx, mdy, mdz));
                        double gp[3];
                        if (has_g && group_root(tbl, mg, gp)) fx = m4_mul(fx, m4_about(gs, gtilt, gp, gdx, gdy, gdz));
                        tuned = 1;
                    }
                }
                if ((dev > 2e-3 || tuned) && dev < 0.5) {
                    for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) e->fix[4 * j + i] = (float)fx.m[i][j];
                    e->state = 2;
                }
            }
        }
    }
    if (e->state != 2) return;
    memcpy(&c->v[2], &e->fix[0], 16); memcpy(&c->v[3], &e->fix[4], 16); memcpy(&c->v[4], &e->fix[8], 16); memcpy(&c->v[6], &e->fix[12], 16);
}
