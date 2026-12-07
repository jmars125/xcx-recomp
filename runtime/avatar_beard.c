// Facial-hair styles in the character creator (docs/character-creator-beards.md; the game side is recomp/avatar_beard.py).
//
// The game keeps a head's facial hair as extended components (higeUA to higeUD for the Mustache, higeDA to higeDD for the Beard)
// whose float the model controller's loop (main+0x32c8a4) sets to 1 or 0 from two flag bits. The Mustache and Beard grids of the
// creator have two items each (none, one icon) and the game keeps only "on or off" of the pick. The head models made by
// tools/beard_mod.py carry one component per style (higeU1.. and higeD1..); this file
//   - makes the two grids as long as the style lists (one item per style, all with the game's one icon),
//   - remembers which item was picked (the game's own word is collapsed to on/off) and which one the cursor is on (the preview),
//   - switches exactly the components of those styles on for the avatar of the creator (any other avatar keeps what the game does),
//   - writes the picked styles to a sidecar file (<profile>/facial-hair.txt) keyed by a hash of the avatar's record, so the style
//     comes back when the avatar is loaded again.
#include "avatar_beard.h"
#include "test_hooks.h"
#include "avatar_hair.h"
#include "romfs_mods.h"
#include "host.h"
#include "cfg.h"
#include "platform/platform.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define UI_TAB 0x5fc          // 16 bit: the creator's tab (5 = hair)
#define UI_CATEGORY 0x708     // the category list's cursor
#define UI_MUSTACHE 0x714     // the Mustache pick (a grid index), loaded from the record's bit 5 as 0 or 1
#define UI_BEARD 0x718        // the Beard pick, bit 6
#define UI_FOCUS 0x758        // 1 while the grid has the focus
#define UI_FACE 0x7c8
#define UI_CATS 0x2918        // the category list widget (+0x498 begin, +0x4a0 end of 36 byte items, kind at +0xa)
#define UI_GRID 0x3f38        // the grid widget (cursor at +0xc, 12 byte items from +0x850 to +0x858)
#define UI_RECORD 0xac        // the avatar record the creator edits
#define UI_CHAR 0x69b30       // the creator's character holder
#define RECORD_BYTES 0x94
#define KIND_MUSTACHE 8
#define KIND_BEARD 9
#define MAX_STYLES 32

static int n_style[2];        // styles per kind: [0] Mustache (upper), [1] Beard (lower)
static int have_cfg;
static char manifest_path[1100];   // the mod's facial-hair-styles.txt (the style counts, and the "mesh" lines of the fit)
static unsigned cfg_at;       // last probe, in UI updates

// XCX_BEARD_PERF=1: the time the hooks take (calls and microseconds per hook), logged every 10 seconds; nothing is measured without it.
enum { PF_COMPONENT, PF_CTL, PF_TICK, PF_HOLDER, PF_SKIN, PF_COUNT };
static uint64_t pf_ns[PF_COUNT], pf_calls[PF_COUNT], pf_last, pf_queries, pf_q_list, pf_q_key, pf_refresh;   // pf_queries: memory state queries (a system call each on Windows)
static int bperf_on(void) { static int v = -1; if (v < 0) v = test_key("XCX_BEARD_PERF") != NULL; return v; }
static uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static uint64_t bperf_begin(void) { return bperf_on() ? now_ns() : 0; }
static void bperf_end(int which, uint64_t t0) {
    if (!t0) return;
    uint64_t t = now_ns();
    pf_ns[which] += t - t0; pf_calls[which]++;
    if (!pf_last) pf_last = t;
    if (t - pf_last > 10000000000ull) {
        rt_log("avatar beard perf (10 s): component %llu calls %llu us, loop %llu calls %llu us, ui update %llu calls %llu us, holder search %llu calls %llu us, skin question %llu calls %llu us, %llu memory queries (%llu for %llu skin lists, %llu for bone table keys)",
               (unsigned long long)pf_calls[PF_COMPONENT], (unsigned long long)(pf_ns[PF_COMPONENT] / 1000), (unsigned long long)pf_calls[PF_CTL], (unsigned long long)(pf_ns[PF_CTL] / 1000),
               (unsigned long long)pf_calls[PF_TICK], (unsigned long long)(pf_ns[PF_TICK] / 1000), (unsigned long long)pf_calls[PF_HOLDER], (unsigned long long)(pf_ns[PF_HOLDER] / 1000),
               (unsigned long long)pf_calls[PF_SKIN], (unsigned long long)(pf_ns[PF_SKIN] / 1000), (unsigned long long)pf_queries, (unsigned long long)pf_q_list, (unsigned long long)pf_refresh, (unsigned long long)pf_q_key);
        pf_queries = pf_q_list = pf_q_key = pf_refresh = 0;
        memset(pf_ns, 0, sizeof pf_ns); memset(pf_calls, 0, sizeof pf_calls); pf_last = t;
    }
}

static int verbose(void) { static int v = -1; if (v < 0) v = test_key("XCX_BEARD_TRACE") != NULL; return v; }

// The style counts: the manifest tools/beard_mod.py writes beside the mod's RomFS folder, or XCX_BEARD_STYLES=<upper>,<lower>.
static void cfg_probe(void) {
    const char *env = cfg_get("XCX_BEARD_STYLES");
    if (env && !strcmp(env, "0")) { have_cfg = 0; return; }
    int u = 0, l = 0;
    if (env && sscanf(env, "%d,%d", &u, &l) == 2) {
        n_style[0] = u > MAX_STYLES ? MAX_STYLES : u; n_style[1] = l > MAX_STYLES ? MAX_STYLES : l;
        have_cfg = n_style[0] + n_style[1] > 0;
        return;
    }
    char probe[1024];
    if (!romfs_mod_file("chr/fc/fc111002.wimdo", probe, sizeof probe)) { have_cfg = 0; return; }
    char *cut = strstr(probe, "/romfs/chr/fc/");
    if (!cut) { have_cfg = 0; return; }
    strcpy(cut, "/facial-hair-styles.txt");
    snprintf(manifest_path, sizeof manifest_path, "%s", probe);
    FILE *f = fopen(probe, "r");
    if (!f) { have_cfg = 0; return; }
    char line[128];
    int uu = 0, ll = 0;
    while (fgets(line, sizeof line, f)) { sscanf(line, "upper %d", &uu); sscanf(line, "lower %d", &ll); }
    fclose(f);
    n_style[0] = uu > MAX_STYLES ? MAX_STYLES : uu; n_style[1] = ll > MAX_STYLES ? MAX_STYLES : ll;
    if (n_style[0] + n_style[1] > 0 && !have_cfg) rt_log("avatar beard: %d Mustache and %d Beard styles (%s)", n_style[0], n_style[1], probe);
    have_cfg = n_style[0] + n_style[1] > 0;
}
static int feature_on(void) {
    static unsigned last = ~0u;
    unsigned now = (unsigned)frame_step_ticks();
    if (last == ~0u || (!have_cfg && now - last > 120)) { last = now; cfg_probe(); }
    return have_cfg;
}

// ---- sidecar: <profile>/facial-hair.txt, one line "<hash> <Mustache style> <Beard style>" per avatar record (the hash leaves out
// the record's two on/off bits). Read once, written when a line changes.
#define SIDE_MAX 512
static struct { uint64_t key; uint8_t st[2]; int8_t face; } side[SIDE_MAX];   // face: the creator's face (0 to 6) the record was written on, -1 for a line an older version wrote
static int side_n, side_read;

#define SIDE_HEAD "xcx-facial-hair-sidecar 2"   // the first line of the file; the format is one line per record: key (hex), Mustache style, Beard style, face
#define SIDE_HEAD_V1 "xcx-facial-hair-sidecar 1"   // the same without the face (still read: the face is added the next time the creator loads the record)
static const char *side_path(char *out, size_t cap) {
    const char *dir = rt_config()->profile;
    if (!dir || snprintf(out, cap, "%s/facial-hair.txt", dir) >= (int)cap) return NULL;
    return out;
}
// The picture file of the grids' icons, in the profile folder: one square picture per face and style (the lower half of the face wearing the
// style, seen the way the game's own grid icons see it), made on the player's machine from pictures of their own game (the tools
// repository's scenarios/facial_hair_icons.py) and never shipped. Without it the grids show the game's icon with the style's number on it.
// File: "XFIC", u32 tile (pixel side of one picture), u32 cols, u32 rows, then rows * tile lines of cols * tile RGBA pixels (sRGB, 8 bits).
// Row r is face r (0 to 6); column c is Mustache style c + 1 for c < 4, Beard style c - 3 for c >= 4. NULL without a profile folder.
const char *avatar_beard_icons_path(void) {
    static char path[1100];
    const char *dir = rt_config()->profile;
    if (!dir || snprintf(path, sizeof path, "%s/facial-hair-icons.bin", dir) >= (int)sizeof path) return NULL;
    return path;
}
static void side_load(void) {
    if (side_read) return;
    side_read = 1;
    char path[1100];
    if (!side_path(path, sizeof path)) return;
    FILE *f = fopen(path, "r");
    if (!f) return;
    char head[64];
    unsigned long long k; unsigned a, b;
    if (!fgets(head, sizeof head, f) || (strcmp(head, SIDE_HEAD "\n") && strcmp(head, SIDE_HEAD_V1 "\n"))) {   // a file of another version (or none) is not read: its lines could mean other styles
        rt_log("avatar beard: %s has no \"%s\" first line, not read", path, SIDE_HEAD);
        fclose(f);
        return;
    }
    char line[128];
    while (side_n < SIDE_MAX && fgets(line, sizeof line, f)) {
        int fc = -1;
        int got = sscanf(line, "%llx %u %u %d", &k, &a, &b, &fc);
        if (got < 3) continue;
        side[side_n].key = k; side[side_n].st[0] = (uint8_t)(a > 8 ? 0 : a); side[side_n].st[1] = (uint8_t)(b > 8 ? 0 : b);
        side[side_n].face = (int8_t)(got == 4 && fc >= 0 && fc <= 6 ? fc : -1);
        side_n++;
    }
    fclose(f);
    rt_log("avatar beard: %d sidecar lines read from %s", side_n, path);
}
static void side_save(void) {
    char path[1100];
    if (!side_path(path, sizeof path)) return;
    static char buf[SIDE_MAX * 40 + 64];   // written whole to a temporary file and renamed: a crash in the middle keeps the old file
    int n = snprintf(buf, sizeof buf, SIDE_HEAD "\n");
    for (int i = 0; i < side_n; i++) n += snprintf(buf + n, sizeof buf - (size_t)n, "%016llx %u %u %d\n", (unsigned long long)side[i].key, side[i].st[0], side[i].st[1], side[i].face);
    if (!plat_file_write_atomic(path, buf, (size_t)n)) rt_log("avatar beard: cannot write %s", path);
}
static int side_find(uint64_t key) { side_load(); for (int i = 0; i < side_n; i++) if (side[i].key == key) return i; return -1; }
// face: the creator's face (0 to 6) of the avatar the record belongs to. The field has no other way to tell which head the player's model wears (the
// game's own record of the player is only known by its hash), so the line keeps it for the fit of the player's facial hair there.
static void side_put(uint64_t key, unsigned up, unsigned low, unsigned face) {
    int i = side_find(key);
    int8_t fc = (int8_t)(face <= 6 ? face : -1);
    if (i < 0) {
        if (!up && !low) return;   // nothing to remember
        if (side_n == SIDE_MAX) { memmove(side, side + 1, sizeof side[0] * (SIDE_MAX - 1)); side_n--; }
        i = side_n++;
        side[i].key = key;
        side[i].face = -1;
    } else if (side[i].st[0] == up && side[i].st[1] == low && (side[i].face == fc || fc < 0)) return;
    side[i].st[0] = (uint8_t)up; side[i].st[1] = (uint8_t)low;
    if (fc >= 0) side[i].face = fc;
    side_save();
    if (verbose()) rt_log("avatar beard: sidecar %016llx -> Mustache %u, Beard %u (%d lines)", (unsigned long long)key, up, low, side_n);
}

// The keys this creator session wrote itself (a pick, or the player editing something else while a style is on): a record with such a key is the avatar
// being edited; a record whose key the sidecar had before is an avatar loaded from somewhere else.
static uint64_t mine[64];
static int mine_n;
static int is_mine(uint64_t key) { for (int i = 0; i < 64 && i < mine_n; i++) if (mine[i] == key) return 1; return 0; }
static void note_mine(uint64_t key) { if (!is_mine(key)) mine[mine_n++ % 64] = key; }
static uint64_t last_key;

static uint64_t record_key(uint64_t rec) {   // FNV-1a of the record without the two on/off bits of byte 0x57
    uint64_t h = 1469598103934665603ull;
    for (int i = 0; i < RECORD_BYTES; i++) {
        uint8_t b = (uint8_t)LD8(rec + i);
        if (i == 0x57) b &= (uint8_t)~0x60;
        h = (h ^ b) * 1099511628211ull;
    }
    return h;
}

// ---- the creator's state
static uint64_t b_ui;                    // the creator's UI object, noted by its update
static uint32_t st[2];                   // the picked items: [0] Mustache, [1] Beard (0 none; item n is style n)
static int hov[2] = {-1, -1};            // the item the grid's cursor is on while a grid has the focus, else -1
static uint32_t shown[2] = {~0u, ~0u};   // the items the avatar was last told to draw
static unsigned tick_seen;               // game ticks at the last UI update
static uint8_t last_rec[RECORD_BYTES];   // the record the picks belong to
static int have_rec;
static int preset_pending = 1;           // the base selection was up and no other avatar was loaded since: the next record that differs from the base's is the preset the player chose

static uint32_t face_of(uint64_t ui) { return LD32(ui + UI_FACE); }
static int creator_live(void) { return b_ui && (unsigned)frame_step_ticks() - tick_seen < 20; }
static uint64_t creator_ctl(uint64_t ui) {   // the model controller of the avatar the creator shows
    uint64_t p = LD64(ui + UI_CHAR);
    if (!p) return 0;
    uint64_t w = LD64(p + 0x28);
    return w ? LD64(w + 0x7e8) : 0;
}
static uint32_t eff(int i) { return hov[i] >= 0 ? (uint32_t)hov[i] : st[i]; }
static int last_kind;                    // the category kind of the last pick (8 Mustache, 9 Beard), 0 before any

// The creator's grid is still on the screen while a confirmation box (discard the edits and return to the base selection) is up over it, but the box stops the
// creator's update, so creator_live() runs out. The overlay keeps the grid's pictures for as long as the box stays, up to two minutes after the last update.
int avatar_hair_dialog(void);
// The box's flag goes down a tick before the creator's update runs again (measured: one frame with neither), so the grid also counts as shown for 30 ticks
// after the box was last seen.
static int creator_shown(void) {
    static unsigned box_seen;
    unsigned now = (unsigned)frame_step_ticks();
    if (avatar_hair_dialog()) box_seen = now ? now : 1;
    return b_ui && (creator_live() || (box_seen && now - box_seen < 30 && now - tick_seen < 7200) || (avatar_hair_dialog() && now - tick_seen < 7200));
}
int avatar_beard_face(void) { uint32_t f = creator_shown() ? face_of(b_ui) : 7; return f <= 6 ? (int)f : -1; }
uint32_t avatar_beard_worn(int upper) { return avatar_beard_face() >= 0 ? st[upper ? 0 : 1] : 0; }
uint32_t avatar_beard_shown(int upper) { return avatar_beard_face() >= 0 ? eff(upper ? 0 : 1) : 0; }
uint32_t avatar_beard_key(int upper) { int f = avatar_beard_face(); uint32_t s = avatar_beard_worn(upper); return f >= 0 && s ? s * AVATAR_BEARD_FACES + (uint32_t)f : 0; }
int avatar_beard_last_kind(void) { return last_kind; }

uint32_t avatar_beard_count(uint64_t ui, int kind, uint32_t real) {
    if (real != 2 || !feature_on() || face_of(ui) > 6) return real;
    uint32_t n = 1u + (uint32_t)n_style[kind == 8];
    static int logged[2];
    if (!logged[kind == 8]++) rt_log("avatar beard: the %s grid has %u items (the game's %u)", kind == 8 ? "Beard" : "Mustache", n, real);
    return n;
}

static int native_ready(void);
#define VROW 0x4000u             // the ids of the style items when their icons are native (below): VROW (+ 0x100 for the Beard) + the style's number
#define VROW_END (VROW + 0x200)
// The item's id once the game's own id vector has had its say (items 0 and 1 come from it): a style item's virtual id, so that it has an icon of its own (native icons).
uint32_t avatar_beard_id(uint64_t ui, int kind, uint32_t index, uint32_t id) {
    if (index >= 1 && feature_on() && face_of(ui) <= 6 && native_ready()) return VROW + (kind == 8 ? 0x100u : 0u) + index;
    return id;
}
uint32_t avatar_beard_item(uint64_t ui, int kind, uint32_t index, uint32_t cur, uint64_t vec) {
    (void)kind;
    if (index < 2 || !feature_on() || face_of(ui) > 6) return cur;
    uint64_t b = LD64(vec), e = LD64(vec + 8);
    if (e < b + 8) return cur;
    return LD32(b + 4);   // every extra item looks like the game's one: the second id
}

void avatar_beard_pick(uint64_t ui, int upper, uint32_t index) {
    if (!feature_on() || face_of(ui) > 6) return;
    int i = upper ? 0 : 1;
    st[i] = (int32_t)index < 0 ? 0 : index;
    last_kind = upper ? AVATAR_BEARD_KIND_MUSTACHE : AVATAR_BEARD_KIND_BEARD;
    rt_log("avatar beard: %s item %u picked", upper ? "Mustache" : "Beard", st[i]);
    uint64_t key = record_key(ui + UI_RECORD);
    side_put(key, st[0], st[1], face_of(ui));
    note_mine(key);
    last_key = key;
}

// The style a face draws natively (tools/beard_mod.py's lists: the mustaches of faces 3 to 6 are styles 1 to 4, the beards of faces 1 to 6 are styles 1 to 6);
// a face without one (face 0) and a record that only says "on" get the first style.
static uint32_t native_style(uint32_t face, int kind) {
    static const uint8_t upper[7] = {0, 0, 0, 1, 2, 3, 4}, lower[7] = {0, 1, 2, 3, 4, 5, 6};
    uint32_t n = face <= 6 ? (kind ? lower[face] : upper[face]) : 0;
    return n ? n : 1;
}

void avatar_beard_loaded(uint64_t ui, uint64_t rec) {
    if (!feature_on() || face_of(ui) > 6) return;
    b_ui = ui;
    uint8_t flags = (uint8_t)LD8(rec + 0x57);
    uint8_t cur[RECORD_BYTES];
    for (int i = 0; i < RECORD_BYTES; i++) cur[i] = (uint8_t)LD8(rec + i);
    int diff = 0;
    if (have_rec) for (int i = 0; i < RECORD_BYTES; i++) diff += cur[i] != last_rec[i] && i != 0x57;
    uint64_t key = record_key(rec);
    // another avatar was loaded: the sidecar knows its styles when it is a saved avatar loaded in the creator. A few bytes changing is the player editing; a record loaded
    // while the base selection is up, or the first one after it, is a preset the player chose: it starts with what the record says (no facial hair, or the face's own),
    // never with what an earlier visit left in the sidecar, and an edit never takes a style back from the sidecar or the face's own.
    int preset = LD16(ui + UI_TAB) < 3 || !have_rec || preset_pending;
    int hov_now = hov[0] >= 0 || hov[1] >= 0;   // the grid's cursor is on an item: the game loads preview records of its own (some bytes differ), never another avatar
    int fresh = !have_rec || (diff > 6 && !hov_now);
    int k = fresh && !preset ? side_find(key) : -1;
    if (fresh && diff > 6 && LD16(ui + UI_TAB) >= 3) preset_pending = 0;   // that was the preset (or a saved avatar, later)
    // Changing the hairstyle (or the hair's colors) in the creator loads a record that differs in more than a few bytes too, but it is still the same avatar: a record the
    // sidecar does not know, loaded after the preset was chosen, keeps the picks the player made (and the sidecar learns them for the new record).
    int keep = fresh && !preset && k < 0 && have_rec;
    if (fresh) {
        for (int i = 0; i < 2; i++) st[i] = k >= 0 ? side[k].st[i] : (keep ? st[i] : 0);
        if (keep) { side_put(key, st[0], st[1], face_of(ui)); if (st[0] || st[1]) note_mine(key); }
        if (verbose() || k >= 0) rt_log("avatar beard: a record %016llx was loaded (%d bytes differ): sidecar %s, Mustache %u, Beard %u", (unsigned long long)key, diff, k >= 0 ? "has it" : "does not know it", st[0], st[1]);
    }
    if (k >= 0 && side[k].face != (int8_t)face_of(ui) && !hov_now) { side[k].face = (int8_t)face_of(ui); side_save(); }   // a line an older version wrote learns its face when the creator loads the record again
    memcpy(last_rec, cur, sizeof cur);
    have_rec = 1;
    last_key = key;
    // while the cursor is over an item the game switches the bit on for its own preview: that is not a pick
    int hovering = hov[0] >= 0 || hov[1] >= 0;
    for (int i = 0; i < 2; i++) {
        int on = flags >> (5 + i) & 1;
        if (!on && !hovering) st[i] = 0;
        else if (on && !st[i] && !hovering && fresh) st[i] = k >= 0 && side[k].st[i] ? side[k].st[i] : native_style(face_of(ui), i);   // "on" with no style yet: a loaded avatar that wears something, else what the face wears natively
        if (st[i] > (uint32_t)n_style[i]) st[i] = (uint32_t)n_style[i];
        if (!hovering) ST32(ui + (i ? UI_BEARD : UI_MUSTACHE), st[i]);
    }
    // a record that was only loaded (not edited here) must not overwrite what the sidecar knows about it
    if (!hovering && !fresh) { side_put(key, st[0], st[1], face_of(ui)); if (st[0] || st[1]) note_mine(key); }
    if (verbose()) rt_log("avatar beard: loaded record %016llx flags %#x (the creator's own record: %d), fresh %d, hovering %d -> Mustache %u, Beard %u", (unsigned long long)key, flags, rec == ui + UI_RECORD, fresh, hovering, st[0], st[1]);
}

// ---- components
static int style_name(const char *nm, int *upper) {   // higeU<n> / higeD<n>: n; 0 for any other name
    if (strncmp(nm, "hige", 4) || (nm[4] != 'U' && nm[4] != 'D') || nm[5] < '0' || nm[5] > '9') return 0;
    *upper = nm[4] == 'U';
    return atoi(nm + 5);
}
static int gname(uint64_t entry, char *out, size_t cap) {
    uint64_t p = LD64(entry);
    if (!p) return 0;
    size_t i = 0;
    for (; i + 1 < cap; i++) { out[i] = (char)LD8(p + i); if (!out[i]) break; }
    out[cap - 1] = 0;
    return 1;
}
// ---- the field: the player's own avatar
// The game keeps the player's avatar record in its game data object (the first of the characters' records, 0xf8 bytes into it, the same 0x94 byte layout the creator edits;
// the name comes first). The picks the creator saved in the sidecar are keyed by that record, so the avatar in the field finds its own line. Only a record the sidecar knows is
// styled: an avatar without picks keeps what the game draws.
#define MAIN_BASE 0x7000000000ull
#define GAMEDATA_PTR (MAIN_BASE + 0x1DC1408ull)   // the game data object (null until a save is loaded), the same pointer runtime/mod_state.c reads
#define GD_PLAYER_RECORD 0xf8u
static uint32_t fst[2];                  // the picks of the player's avatar in the field: [0] Mustache, [1] Beard
static int fst_valid;                    // the sidecar knows the player's record
static int fst_face = -1;                // the face (0 to 6) the sidecar line was written on, -1 when the line is from an older version
static unsigned fst_tick = ~0u;
static void field_styles(void) {         // read again at most twice a second: a loop of the controller asks many times
    unsigned now = (unsigned)frame_step_ticks();
    if (fst_tick != ~0u && now - fst_tick < 30) return;
    fst_tick = now;
    fst_valid = 0; fst[0] = fst[1] = 0; fst_face = -1;
    uint64_t gd = LD64(GAMEDATA_PTR);
    if (!gd) return;
    uint64_t key = record_key(gd + GD_PLAYER_RECORD);
    int i = side_find(key);
    static uint64_t logged_key; static int logged_found = -1;
    if (verbose() && (key != logged_key || (i >= 0) != logged_found)) {   // once per change: the game's record of the player, and whether the sidecar knows it
        logged_key = key; logged_found = i >= 0;
        rt_log("avatar beard: the player's record in the game data is %016llx (name %.8s): %s", (unsigned long long)key, (const char *)(uintptr_t)(gd + GD_PLAYER_RECORD), i >= 0 ? "the sidecar has picks for it" : "no picks in the sidecar");
    }
    if (i < 0) return;
    fst[0] = side[i].st[0]; fst[1] = side[i].st[1]; fst_face = side[i].face;
    fst_valid = 1;
}
static int cur_field;          // the model being built is the player's avatar in the field (set by the component hook)
static void field_fit_publish(uint64_t ctl);   // the player's model was seen with these picks: the fit puts the player's Modify values on it (below)

static uint64_t cur_ctl;       // the controller whose loop is running
static uint64_t styled_ctl;    // the controller that shows picked styles (the creator's avatar), refreshed by the UI update

static void ctl_body(Cpu *c);
void avatar_beard_ctl(Cpu *c) { uint64_t t0 = bperf_begin(); ctl_body(c); bperf_end(PF_CTL, t0); }
static void ring_note(uint64_t ctl);
static void ctl_body(Cpu *c) {
    cur_ctl = c->x[0];
    ring_note(cur_ctl);
    if (verbose()) {   // what the game data holds for the player now, to compare with the creator's last record (the sidecar line written for it)
        static uint64_t gd_logged;
        uint64_t gd = LD64(GAMEDATA_PTR), k = gd ? record_key(gd + GD_PLAYER_RECORD) : 0;
        if (k != gd_logged) { gd_logged = k; rt_log("avatar beard: the player's record in the game data is now %016llx (name %.8s), the creator's last was %016llx", (unsigned long long)k, gd ? (const char *)(uintptr_t)(gd + GD_PLAYER_RECORD) : "", (unsigned long long)last_key); }
    }
    if (verbose()) {
        static unsigned n;
        if (n++ < 40) {
            rt_log("avatar beard: facial-hair loop for controller %#llx (flags %#x, dirty %#x; the creator's is %#llx)", (unsigned long long)cur_ctl, LD32(cur_ctl + 0x2bc), LD32(cur_ctl + 0x2c0), (unsigned long long)styled_ctl);
        }
    }
}

// Which components draw for the controller now: 1 when the creator's avatar (or the player's in the field) and the item picked or under the cursor is n.
static int wanted(const char *nm, int *styled) {
    *styled = 0;
    if (!feature_on() || !cur_ctl) return 0;
    uint32_t mu, be;
    if (cur_field) { mu = fst[0]; be = fst[1]; }
    else if (creator_live() && cur_ctl == styled_ctl) { mu = eff(0); be = eff(1); }
    else return 0;
    *styled = 1;
    int up, n = style_name(nm, &up);
    return n && (uint32_t)n == (up ? mu : be);
}

// The numbered components (higeU<n>, higeD<n>) exist only in the head files of tools/beard_mod.py and the game never sets them, so the game's own value
// stays in their float: on a head the game builds fresh it is "visible" (the flat dark mask on the Base Selection avatar). Every time the game's loop sets one of its own
// facial-hair components the whole list of the head is swept: the numbered ones are 0 (off) unless this is the creator's avatar and the item picked or under the cursor
// is theirs. XCX_BEARD_NOFIX=1 switches the sweep of the other avatars off (a control for the tests); XCX_BEARD_DUMP=1 logs every sweep with the floats found.
static int hige_name(uint64_t name_ptr) {   // the name at name_ptr starts with "hige"
    return LD8(name_ptr) == 'h' && LD8(name_ptr + 1) == 'i' && LD8(name_ptr + 2) == 'g' && LD8(name_ptr + 3) == 'e';
}
static int hige_numbered(uint64_t name_ptr) {   // higeU<digit> or higeD<digit>: reads six characters, no more
    if (!hige_name(name_ptr)) return 0;
    uint8_t k = (uint8_t)LD8(name_ptr + 4), d = (uint8_t)LD8(name_ptr + 5);
    return (k == 'U' || k == 'D') && d >= '0' && d <= '9';
}
static float f32_at(uint64_t a) { uint32_t b = LD32(a); float v; memcpy(&v, &b, sizeof v); return v; }


// ---- which model in the field is the player's
// Every model the game builds has a holder record: the controller's address, the word 0x0000010100000008, and 96 bytes before it a pointer to the request object the model was
// built from (its first word is the vtable at main+0x1c4a368, the model's name sits inline at +0x20: "myAvatar" for the player on foot, "cockpit_myAvatar" in a Skell's cockpit,
// "presetpc0011" for a party member). Nothing points from the controller to its holder, so the holder is found once by looking for the controller's address in the alias region; after that
// the cached holder is re-read each time. A hired or recruited avatar that wears the same head file is built from a request with another name, so it is not the player's.
#define HOLDER_VTBL (MAIN_BASE + 0x1c4a368ull)
#define HOLDER_TAG 0x0000010100000008ull
static int heap_readable(uint64_t a, uint64_t n) {
    uint64_t end;
    pf_queries++;
    int st = plat_mem_state(a, a + n, &end);
    return (st == PLAT_PROT_RW || st == PLAT_PROT_READ) && end >= a + n;
}
// The range is committed and readable throughout: its pages may differ in protection (the page write tracking leaves some read-only), so it is walked state by state.
static int span_readable(uint64_t a, uint64_t n) {
    while (n) {
        uint64_t end;
        int st = plat_mem_state(a, a + n, &end);
        if ((st != PLAT_PROT_RW && st != PLAT_PROT_READ) || end <= a) return 0;
        if (end >= a + n) return 1;
        n -= end - a; a = end;
    }
    return 1;
}
static void committed_runs(uint64_t base, uint64_t size, uint64_t *lo, uint64_t *len, int *nr, int max);
static int holder_name_is_player(uint64_t holder) {   // -1: the holder is gone or not a holder, 0: another model, 1: the player's
    if (!heap_readable(holder - 96, 104) || LD64(holder + 8) != HOLDER_TAG) return -1;
    uint64_t req = LD64(holder - 96);
    if (!req || !heap_readable(req, 0x60) || LD64(req) != HOLDER_VTBL) return -1;
    char nm[41];
    for (int i = 0; i < 40; i++) nm[i] = (char)LD8(req + 0x20 + i);
    nm[40] = 0;
    static const char *own;   // XCX_BEARD_OWN_NAME (a test key) stands in for the player's name to check that a model with another name is left alone
    if (!own) { const char *k = test_key("XCX_BEARD_OWN_NAME"); own = k && *k ? k : "myAvatar"; }
    return strstr(nm, own) != NULL;
}
// Every holder record seen sits at the same place in a 4 KiB aligned block of the alias region (the address of the controller word ends in 0xb28), so one read per block finds it
// (a few milliseconds for the region, where reading every word took 100 to 200 ms). The records are in the game's own memory pool, below ALIAS_POOL_END; the pages above hold the
// mapped GPU memory, which the graphics code remaps while the game runs, and a read there from another thread than the game's can fault (seen as a host crash). This search runs
// on the palette builder's thread as well as the game's, so it stays below that line.
#define HOLDER_OFF 0xb28ull
#define ALIAS_POOL_END 0x400000000ull
static uint64_t find_holder(uint64_t ctl) {
    const RtGuestLayout *L = mem_layout();
    uint64_t lo[256], len[256]; int nr = 0;
    committed_runs(L->alias.base, L->alias.size, lo, len, &nr, 256);
    for (int r = 0; r < nr; r++) {
        uint64_t end = lo[r] + len[r];
        if (end > ALIAS_POOL_END) end = ALIAS_POOL_END;
        uint64_t at = (lo[r] & ~0xfffull) + HOLDER_OFF;
        if (at < lo[r]) at += 0x1000;
        for (; at + 8 <= end; at += 0x1000)
            if (LD64(at) == ctl && holder_name_is_player(at) >= 0) return at;
    }
    return 0;
}
#define PM_CACHE 8
static struct { uint64_t ctl, holder; unsigned tick, wait; int tries; } pm[PM_CACHE];   // wait: ticks before the next search for a controller without a holder
static int model_is_players_body(uint64_t ctl) {   // the model whose controller is ctl was built for the player's own avatar
    unsigned now = (unsigned)frame_step_ticks();
    int slot = -1, free_slot = -1;
    for (int i = 0; i < PM_CACHE; i++) { if (pm[i].ctl == ctl) { slot = i; break; } if (!pm[i].ctl && free_slot < 0) free_slot = i; }
    if (slot >= 0 && pm[slot].holder) {
        int v = holder_name_is_player(pm[slot].holder);
        if (v >= 0 && LD64(pm[slot].holder) == ctl) return v;
        pm[slot].holder = 0;
    }
    if (slot < 0) slot = free_slot >= 0 ? free_slot : (int)(now % PM_CACHE);
    else if (pm[slot].tick && (pm[slot].tries >= 40 || now - pm[slot].tick < pm[slot].wait)) return 0;   // no holder a moment ago: the search is made again every 6 ticks, 40 times at most
    if (pm[slot].ctl != ctl) { pm[slot].tries = 0; pm[slot].wait = 6; }
    pm[slot].ctl = ctl; pm[slot].tick = now;
    uint64_t t0 = bperf_begin(), tv = verbose() ? now_ns() : 0;
    pm[slot].holder = find_holder(ctl);
    bperf_end(PF_HOLDER, t0);
    if (!pm[slot].holder) pm[slot].tries++;
    int v = pm[slot].holder ? holder_name_is_player(pm[slot].holder) : -1;
    if (verbose()) {
        char nm[41] = "";
        if (pm[slot].holder) { uint64_t req = LD64(pm[slot].holder - 96); for (int i = 0; i < 40; i++) nm[i] = (char)LD8(req + 0x20 + i); nm[40] = 0; }
        rt_log("avatar beard: controller %#llx: holder %#llx, model name \"%s\" (%s; the search took %llu us)", (unsigned long long)ctl, (unsigned long long)pm[slot].holder, nm, v > 0 ? "the player's" : v == 0 ? "not the player's" : "no holder found", (unsigned long long)((now_ns() - tv) / 1000));
    }
    return v > 0;
}

// ---- which skin in the field is the player's (the hair fit, runtime/avatar_hair.c)
// The controller's loop runs when the game builds or rebuilds a model; the controllers it ran for lately are kept in a ring. A controller of an avatar (a creator model:
// flags at +0x2bc with bit 2 and bit 3 for a male or bit 4 for a female) is asked, when one of its skins is looked up, whether it is the player's own model (model_is_players:
// the holder record with the name "myAvatar"; asked again every 6 ticks while it says no). A controller holds its model parts as a list of 16 byte
// entries from +0x190 (seven of them); a part keeps an array of 0x180 byte slots from +0xb0 whose first word points to a unit that holds the skin object (the one the palette
// builder serves bone by bone) at +0x3e0. Nothing points from the skin back, so a skin is looked up in the recent controllers.
// A model the game builds for a cutscene is a copy of the avatar with no holder record. Its hair is the player's when the bone table of the hair skin (the inverse binds and
// names, which differ between hair files) equals one of a skin of the player's own model that was seen before.
static int model_is_players(uint64_t ctl);
#define RING_N 16
#define CTL_PARTS 0x190
#define CTL_SKINS 56   // 7 parts of 8 slots
// kind: 1 the player's own model, else not (asked again every 6 ticks while an avatar's controller is not). skins: the skin objects the controller's parts hold, read
// from memory at skins_tick and then compared as plain numbers, so asking whether a skin is a controller's costs no memory query (on Windows each query is a system call).
static struct { uint64_t ctl; unsigned tick, try_tick, skins_tick; int kind, n_skins; uint64_t skins[CTL_SKINS]; } ring[RING_N];
static volatile int ring_lock;   // the ring is noted by the game's thread and asked by the palette builder's thread; nothing under the lock reads guest memory
#define RING_LOCK() while (__atomic_exchange_n(&ring_lock, 1, __ATOMIC_ACQUIRE)) {}
#define RING_UNLOCK() __atomic_store_n(&ring_lock, 0, __ATOMIC_RELEASE)
static uint64_t player_keys[32];   // bone table hashes of hair skins of the player's own model
static int n_player_keys;
static int ctl_is_avatar(uint64_t ctl) { uint32_t f = LD32(ctl + 0x2bc) & 0x1c; return f == 0xc || f == 0x14; }
static void ring_note(uint64_t ctl) {   // the model controller's loop
    unsigned now = (unsigned)frame_step_ticks();
    int at = -1, old = 0;
    RING_LOCK();
    for (int i = 0; i < RING_N; i++) {
        if (ring[i].ctl == ctl) { at = i; break; }
        if ((int)(ring[i].tick - ring[old].tick) < 0) old = i;
    }
    if (at < 0) { at = old; ring[at].ctl = ctl; ring[at].kind = 0; ring[at].try_tick = 0; }
    ring[at].tick = now;
    ring[at].skins_tick = now - 1000;   // the loop built or rebuilt the model: its skins are read again at the next question
    RING_UNLOCK();
}
static int ptr_ok(uint64_t v, uint64_t n) { return v > 0x100000ull && v < (1ull << 40) && !(v & 7) && heap_readable(v, n); }
static int ctl_skins(uint64_t ctl, uint64_t *out) {   // the skin objects of the controller's parts; only an avatar's model can be the player's, so no other model is read
    int n = 0;
    if (!ptr_ok(ctl, 0x300) || !ctl_is_avatar(ctl)) return 0;
    for (int k = 0; k < 7; k++) {
        uint64_t part = LD64(ctl + CTL_PARTS + 0x10ull * k);
        if (!ptr_ok(part, 0xb8)) continue;
        for (int j = 0; j < 8; j++) {
            uint64_t slot = part + 0xb0 + 0x180ull * j;
            if (!ptr_ok(slot, 8)) break;
            uint64_t unit = LD64(slot);
            if (ptr_ok(unit, 0x3e8) && n < CTL_SKINS) { uint64_t sk = LD64(unit + 0x3e0); if (sk) out[n++] = sk; }
        }
    }
    return n;
}
// Reads the skins again of the controllers whose list is old: a model that was built a moment ago every 6 ticks (its parts come one after the other), the others every
// second. At most two controllers per call, so a crowd of models does not make one frame pay for all of them.
static void ring_refresh(unsigned now) {
    int budget = 2;
    for (int i = 0; i < RING_N && budget > 0; i++) {
        uint64_t ctl, skins[CTL_SKINS];
        unsigned age_loop, age_list;
        RING_LOCK();
        ctl = ring[i].ctl; age_loop = now - ring[i].tick; age_list = now - ring[i].skins_tick;
        RING_UNLOCK();
        if (!ctl || age_list < (age_loop < 120 ? 6u : 60u)) continue;
        budget--;
        uint64_t q0 = pf_queries;
        int n = ctl_skins(ctl, skins);
        pf_q_list += pf_queries - q0; pf_refresh++;
        RING_LOCK();
        if (ring[i].ctl == ctl) { memcpy(ring[i].skins, skins, sizeof(uint64_t) * (size_t)n); ring[i].n_skins = n; ring[i].skins_tick = now; }
        RING_UNLOCK();
    }
}
static uint64_t skin_key(uint64_t skin) {   // FNV-1a over the bone table's elements; 0 when the table cannot be read
    uint64_t tbl = ptr_ok(skin, 0x138) ? LD64(skin + 0x130) : 0, h = 1469598103934665603ull;
    if (!tbl) return 0;
    int n = 0;
    uint64_t ok_end = 0;   // the table is checked by the run of readable memory it lies in, not element by element
    for (int k = 0; k < 80; k++) {
        uint64_t el = tbl + 0xb8ull * (uint64_t)k;
        if (el + 0xb8 > ok_end) {
            uint64_t end;
            pf_queries++;
            int st = plat_mem_state(el, el + 0xb8, &end);
            if ((st != PLAT_PROT_RW && st != PLAT_PROT_READ) || end < el + 0xb8) return 0;
            ok_end = end;
        }
        uint32_t off = LD32(el);
        if (!off || off > 0x8000) break;
        for (int i = 0; i < 0xb8; i += 8) h = (h ^ LD64(el + (uint64_t)i)) * 1099511628211ull;
        n++;
    }
    return n ? h : 0;
}
static uint64_t skin_key_cached(uint64_t skin) {   // skin_key reads every element of the bone table with a memory query each: kept per skin for ten seconds
    static struct { uint64_t skin, key; unsigned tick; } kc[256];
    unsigned now = (unsigned)frame_step_ticks();
    unsigned slot = (unsigned)(((skin >> 4) * 0x9E3779B1u) >> 24) & 255;
    if (kc[slot].skin == skin && kc[slot].tick && now - kc[slot].tick < 600) return kc[slot].key;
    uint64_t q0 = pf_queries;
    uint64_t k = skin_key(skin);
    pf_q_key += pf_queries - q0;
    kc[slot].skin = skin; kc[slot].key = k; kc[slot].tick = now | 1u;
    return k;
}
static int key_known(uint64_t key) { for (int i = 0; i < n_player_keys; i++) if (player_keys[i] == key) return 1; return 0; }
static int player_skin_body(uint64_t skin, int *female) {
    ring_refresh((unsigned)frame_step_ticks());
    for (int i = 0; i < RING_N; i++) {
        uint64_t ctl;
        int held = 0;
        RING_LOCK();
        ctl = ring[i].ctl;
        for (int k = 0; ctl && k < ring[i].n_skins; k++) if (ring[i].skins[k] == skin) { held = 1; break; }
        RING_UNLOCK();
        if (!held) continue;
        *female = (LD32(ctl + 0x2bc) & 0x10) ? 1 : (LD32(ctl + 0x2bc) & 0x8) ? 0 : -1;
        if (ring[i].kind != 1 && ctl_is_avatar(ctl) && (unsigned)frame_step_ticks() - ring[i].try_tick >= 6) {   // the holder record may be made a moment after the controller's first loop
            ring[i].try_tick = (unsigned)frame_step_ticks();
            ring[i].kind = model_is_players(ctl) ? 1 : 0;
        }
        if (ring[i].kind == 1) {
            uint64_t key = skin_key_cached(skin);
            if (key && !key_known(key) && n_player_keys < 32) player_keys[n_player_keys++] = key;
            return 1;
        }
        if (!ctl_is_avatar(ctl)) return 0;
        uint64_t key = skin_key_cached(skin);
        return key && key_known(key);   // a copy of the avatar built for a cutscene
    }
    return 0;
}
// The skin object the palette builder serves belongs to the player's own model (on foot, in a cockpit, or its copy in a cutscene). *female: 1 a female model, 0 a male one, -1 not known.
static int player_skin_timed(uint64_t skin, int *female);
int avatar_beard_player_skin(uint64_t skin, int *female) { uint64_t t0 = bperf_begin(); int r = player_skin_timed(skin, female); bperf_end(PF_SKIN, t0); return r; }
static int player_skin_timed(uint64_t skin, int *female) {   // one answer per skin for a tenth of a second (a yes for a second): the palette builder asks for every bone of every model
    static struct { uint64_t skin; unsigned tick; int res, female; } memo[1024];
    unsigned now = (unsigned)frame_step_ticks();
    unsigned slot = (unsigned)(((skin >> 4) * 0x9E3779B1u) >> 22) & 1023;
    if (memo[slot].skin == skin && (int)(now - memo[slot].tick) < (memo[slot].res ? 60 : 6)) { *female = memo[slot].female; return memo[slot].res; }
    int f = -1, r = player_skin_body(skin, &f);
    memo[slot].skin = skin; memo[slot].tick = now; memo[slot].res = r; memo[slot].female = f;
    *female = f;
    return r;
}
static volatile int pm_lock;   // model_is_players is asked by the component hook (the game's thread) and by the palette builder's hook (another thread)
static int model_is_players(uint64_t ctl) {
    while (__atomic_exchange_n(&pm_lock, 1, __ATOMIC_ACQUIRE)) {}
    int v = model_is_players_body(ctl);
    __atomic_store_n(&pm_lock, 0, __ATOMIC_RELEASE);
    return v;
}
static void component_body(Cpu *c);
void avatar_beard_component(Cpu *c) { uint64_t t0 = bperf_begin(); component_body(c); bperf_end(PF_COMPONENT, t0); }
static void component_body(Cpu *c) {
    uint64_t F = c->x[0];
    uint32_t index = (uint32_t)c->x[1];
    if (index > 255) return;
    uint64_t arr = LD64(F + 0x10), entry = arr + (uint64_t)index * 0xb0;
    char text[32];
    if (!gname(entry, text, sizeof text) || strncmp(text, "hige", 4)) return;
    float value;
    memcpy(&value, &c->v[0], sizeof value);
    if (!feature_on()) return;
    cur_field = 0;
    if (!creator_shown()) {   // not the creator's avatar: the player's own in the field is the one whose head carries the numbered components, when the sidecar knows its record
        uint64_t d = LD64(F), n = d ? LD32(d + 0x74) : 0;
        int numbered = 0;
        for (uint32_t i = 0; i < n && i < 256 && !numbered; i++) { uint64_t np = LD64(arr + (uint64_t)i * 0xb0); numbered = np && hige_numbered(np); }
        if (numbered && cur_ctl && model_is_players(cur_ctl)) { field_styles(); cur_field = fst_valid; if (cur_field) field_fit_publish(cur_ctl); }
    }
    int styled;
    int want = wanted(text, &styled);
    static int nofix = -1, dump = -1;
    if (nofix < 0) { nofix = test_key("XCX_BEARD_NOFIX") != NULL; dump = test_key("XCX_BEARD_DUMP") != NULL; }
    uint64_t def = LD64(F);
    uint32_t count = def ? LD32(def + 0x74) : 0;
    static unsigned dumped;
    char seen[320]; size_t sn = 0;
    seen[0] = 0;
    for (uint32_t i = 0; i < count && i < 256; i++) {
        uint64_t e = arr + (uint64_t)i * 0xb0, np = LD64(e);
        if (!np || !hige_name(np)) continue;
        int num = hige_numbered(np);
        if (dump && dumped < 400 && sn < sizeof seen - 24) {
            char nm[32]; gname(e, nm, sizeof nm);
            sn += (size_t)snprintf(seen + sn, sizeof seen - sn, " %s=%.0f", nm, f32_at(e + 0xa4));
        }
        if (!styled && (!num || nofix)) continue;   // another avatar: only the numbered ones, off; the game's own names are its business
        char nm[32]; int s;
        gname(e, nm, sizeof nm);
        float v = styled ? (wanted(nm, &s) ? 1.0f : 0.0f) : 0.0f;
        uint32_t bits;
        memcpy(&bits, &v, sizeof bits);
        ST32(e + 0xa4, bits);
    }
    if (dump && dumped < 400) {
        dumped++;
        rt_log("avatar beard: sweep of %#llx at %s: styled %d, nofix %d, floats before:%s", (unsigned long long)F, text, styled, nofix, seen);
    }
    if (styled) { value = want ? 1.0f : 0.0f; memcpy(&c->v[0], &value, sizeof value); }   // the creator's avatar: the game's own components follow the picks too
    else if (!nofix && hige_numbered(LD64(entry))) { value = 0.0f; memcpy(&c->v[0], &value, sizeof value); }
}


// ---- the fit: Modify for facial hair (the player's adjustment of where a style sits and how big it is)
//
// The hair side moves a hair by rewriting the bind of its own bones; a facial-hair style has no bones of its own (it is skinned to the face's jaw and head
// bones, which the face meshes use too), so its vertices are moved instead: each style is a mesh of its own on the head's vertex buffers, and the vertex
// stream of the head sits in guest memory as it was in the file. tools/beard_mod.py lists, for every numbered style mesh, where its vertices are in the stream
// and the bytes of its first and last used vertex ("mesh" lines of facial-hair-styles.txt); a background thread finds the stream in the guest's memory by
// those bytes. The values of a style (scale, three shifts, a tilt about the left/right axis) are turned into new positions (and the normals and tangents
// turned with the tilt) from the vertices as they were found; the GPU picks the new bytes up with the page's write tracking.
#define FIT_MESHES 96
#define FIT_INST 4
typedef struct {
    int face, upper, n;
    uint32_t voff, stride, first, last, nidx;
    uint8_t sigf[48], sigl[48];
    uint32_t *idx;                 // the used vertices
    float *orig;                   // their positions, normals and tangents as the file has them (5 words each), taken from the first copy of the stream that still had them
    double pivot[3];               // the middle of the style
} FitMesh;
typedef struct { int n; uint64_t base[FIT_INST]; } FitInst;   // base: the addresses of the copies of the vertex stream
static FitMesh fmesh[FIT_MESHES];
static FitInst finst[FIT_MESHES];
static int fmesh_n, fit_read;
static const char *const head_names[7] = {"fc111002", "fc121001", "fc121002", "fc121003", "fc131001", "fc131002", "fc131003"};
static volatile unsigned fit_scans;   // the streams were found afresh this many times (a scan that found them)
static volatile int fit_state[7];   // per face: 0 not looked for, 1 scanning, 2 found (finst filled), 3 not found
static uint64_t fit_fail_ns[7], fit_scanned;   // when a look for the stream failed; the bytes the last scan went through
static void shot_request(void);
static volatile int fit_dirty;      // the vertices must be written again: 1 every style that has values (after a find), 2 the style Modify edits (a change); done by the UI update, a guest thread

static int hexval(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
static int hexbytes(const char *s, uint8_t *out, size_t cap) {
    size_t n = 0;
    while (hexval(s[0]) >= 0 && hexval(s[1]) >= 0 && n < cap) { out[n++] = (uint8_t)(hexval(s[0]) * 16 + hexval(s[1])); s += 2; }
    return (int)n;
}
static void fit_read_manifest(void) {
    if (fit_read || !manifest_path[0]) return;
    fit_read = 1;
    FILE *f = fopen(manifest_path, "r");
    if (!f) return;
    char *line = malloc(1 << 16);
    while (line && fgets(line, 1 << 16, f) && fmesh_n < FIT_MESHES) {
        char head[16], tag[8], sf[160], sl[160]; unsigned voff, stride, first, last; int at = 0;
        if (sscanf(line, "mesh %15s %7s %u %u %u %u %159s %159s %n", head, tag, &voff, &stride, &first, &last, sf, sl, &at) < 8 || !at) continue;
        int face = -1;
        for (int i = 0; i < 7; i++) if (!strcmp(head, head_names[i])) face = i;
        // fit_write rewrites the position (+0), normal (+28) and tangent (+32) of each listed vertex, so a vertex is at least
        // 36 bytes, and every listed vertex lies in first..last, the run fit_mesh_here checks is readable. The file comes
        // with a mod, so a line that breaks either rule is skipped and logged rather than trusted.
        if ((tag[0] != 'U' && tag[0] != 'D') || face < 0 || stride < 36 || stride > 48 || first > last || last > 65535) {
            rt_log("avatar beard fit: skipped a mesh line (bad head, tag, stride %u or range %u-%u)", stride, first, last);
            continue;
        }
        FitMesh *m = &fmesh[fmesh_n];
        m->face = face; m->upper = tag[0] == 'U'; m->n = atoi(tag + 1);
        m->voff = voff; m->stride = stride; m->first = first; m->last = last;
        if (hexbytes(sf, m->sigf, 48) != (int)stride || hexbytes(sl, m->sigl, 48) != (int)stride) continue;
        // the used vertices: ranges "3-17,20,22-40"
        uint32_t cap = 256, n = 0, *idx = malloc(cap * sizeof *idx);
        for (const char *p = line + at; idx && *p && *p != '\n';) {
            char *e; unsigned long a = strtoul(p, &e, 10), b = a;
            if (e == p) break;
            if (*e == '-') b = strtoul(e + 1, &e, 10);
            if (a < first || b > last || a > b) { n = 0; break; }   // outside the checked run: drop the line
            for (unsigned long k = a; k <= b; k++) {
                if (n == cap) { uint32_t *g = realloc(idx, 2 * cap * sizeof *idx); if (!g) { n = 0; break; } idx = g; cap *= 2; }
                idx[n++] = (uint32_t)k;
            }
            if (!n) break;
            p = *e == ',' ? e + 1 : e;
        }
        if (!idx || !n) { free(idx); rt_log("avatar beard fit: skipped a mesh line (vertex list empty or outside %u-%u)", first, last); continue; }
        m->idx = idx; m->nidx = n;
        fmesh_n++;
    }
    free(line);
    fclose(f);
    rt_log("avatar beard fit: %d style meshes listed in %s", fmesh_n, manifest_path);
}

// The guest memory that can hold the stream: the committed read-write runs of the heap and of the alias region (the rest of the reservations
// faults when read).
static void committed_runs(uint64_t base, uint64_t size, uint64_t *lo, uint64_t *len, int *nr, int max) {
    for (uint64_t a = base; a < base + size && *nr < max;) {
        uint64_t end = base + size;
        int stt = plat_mem_state(a, base + size, &end);
        if (end <= a) break;
        if (stt == PLAT_PROT_RW || stt == PLAT_PROT_READ) { lo[*nr] = a; len[*nr] = end - a; (*nr)++; }
        a = end;
    }
}
// The committed runs of the last scan: a candidate stream lies somewhere in them, but a mesh's vertices may run past the end of the run it starts in, and reading
// there faults (host crash on the scan thread, seen on face 0), so every range a check reads is first tested against these.
static uint64_t scan_lo[512], scan_len[512];
static int scan_nr;
static int range_readable(uint64_t a, uint64_t n) {
    for (int r = 0; r < scan_nr; r++) if (a >= scan_lo[r] && a + n <= scan_lo[r] + scan_len[r]) return span_readable(a, n);   // still committed now, too
    return 0;
}
static int scan_for(const uint8_t *key, size_t klen, uint64_t *hits, int maxh) {
    const RtGuestLayout *L = mem_layout();
    int nh = 0, nr = 0;
    uint64_t *lo = scan_lo, *len = scan_len;
    committed_runs(L->heap.base, L->heap.size, lo, len, &nr, 256);
    committed_runs(L->alias.base, L->alias.size, lo, len, &nr, 256);
    scan_nr = nr;
    uint64_t k0; memcpy(&k0, key, 8);
    fit_scanned = 0;
    for (int r = 0; r < nr; r++) fit_scanned += len[r];
    // The game keeps committing and freeing heap while this runs (a loading screen most of all), and a read of a page that was freed after the runs were listed is a fault on
    // this thread. So the run is read in chunks and each chunk is checked against the memory state right before it is read, which leaves a window of microseconds.
    const uint64_t CH = 1ull << 20;
    for (int r = 0; r < nr && nh < maxh; r++) {
        for (uint64_t off = 0; off < len[r] && nh < maxh; off += CH) {
            uint64_t n = len[r] - off < CH + 16 ? len[r] - off : CH + 16;   // a little past the chunk, so that a key across the boundary is seen
            if (n < klen || !span_readable(lo[r] + off, n)) continue;
            const uint8_t *p = (const uint8_t *)(uintptr_t)(lo[r] + off);
            uint64_t words = (n < CH ? n : CH) / 4;
            for (uint64_t i = 0; i < words && i * 4 + klen <= n && nh < maxh; i++) {
                uint64_t v; memcpy(&v, p + i * 4, 8);
                if (v == k0 && !memcmp(p + i * 4, key, klen)) hits[nh++] = (uint64_t)(uintptr_t)(p + i * 4);
            }
        }
    }
    return nh;
}

// The vertex of a style mesh at stream address S: whether it is the file's (an edit of ours moves only the position and the packed normal and tangent: the weight word and the
// texture coordinates, bytes 12 to 24, stay) and, when it is exactly the file's, the first look at its vertices (the originals every later edit starts from).
static int fit_same_vertex(uint64_t S, const FitMesh *m, uint32_t vertex, const uint8_t *sig, int exact) {
    const uint8_t *v = (const uint8_t *)(uintptr_t)(S + m->voff + (uint64_t)vertex * m->stride);
    return exact ? !memcmp(v, sig, m->stride) : (m->stride < 24 || !memcmp(v + 12, sig + 12, 12));
}
static int fit_mesh_here(uint64_t S, const FitMesh *m, int exact) {
    uint64_t a = S + m->voff + (uint64_t)m->first * m->stride, b = S + m->voff + (uint64_t)m->last * m->stride + m->stride;
    if (b <= a || !range_readable(a, b - a)) return 0;   // the whole run of vertices must lie in one committed run
    return fit_same_vertex(S, m, m->first, m->sigf, exact) && fit_same_vertex(S, m, m->last, m->sigl, exact);
}
static void fit_capture(FitMesh *m, uint64_t S) {
    if (m->orig) return;
    float *o = malloc((size_t)m->nidx * 5 * sizeof *o);
    if (!o) return;
    double c[3] = {0, 0, 0};
    for (uint32_t i = 0; i < m->nidx; i++) {
        uint64_t v = S + m->voff + (uint64_t)m->idx[i] * m->stride;
        float *q = o + (size_t)i * 5;
        memcpy(q, (const void *)(uintptr_t)v, 12);
        uint32_t nrm, tan; memcpy(&nrm, (const void *)(uintptr_t)(v + 28), 4); memcpy(&tan, (const void *)(uintptr_t)(v + 32), 4);
        memcpy(q + 3, &nrm, 4); memcpy(q + 4, &tan, 4);
        for (int a = 0; a < 3; a++) c[a] += q[a];
    }
    for (int a = 0; a < 3; a++) m->pivot[a] = c[a] / m->nidx;
    m->orig = o;
}

// One scan at a time across all faces: the scan's buffers (fresh[], scan_lo, scan_len, scan_nr) are shared, and a change of face can ask for a
// scan while another face's is still walking the heap. fit_locate takes the flag; the scan gives it back after its result is published.
static volatile int scan_busy;
static void fit_scan_done(int face, int state) {
    __atomic_store_n(&fit_state[face], state, __ATOMIC_RELEASE);
    __atomic_store_n(&scan_busy, 0, __ATOMIC_RELEASE);
}
static void fit_scan_fn(void *arg) {
    int face = (int)(intptr_t)arg;
    uint64_t t0 = now_ns();
    int first = -1, total = 0;
    for (int i = 0; i < fmesh_n; i++) if (fmesh[i].face == face) { total++; if (first < 0) first = i; }
    if (first < 0) { fit_scan_done(face, 3); return; }
    FitMesh *m0 = &fmesh[first];
    // the first mesh's first vertex is looked for by the 12 bytes an edit never changes (the weight word and the texture coordinates, bytes 12 to 24): its position
    // may have been moved already
    uint64_t hits[16];
    int nh = scan_for(m0->sigf + 12, 12, hits, 16);
    static FitInst fresh[FIT_MESHES];   // one scan at a time (the state says so): the copies found are put in place only when there are some
    for (int i = 0; i < fmesh_n; i++) fresh[i].n = 0;
    int found = 0;
    for (int h = 0; h < nh && found < FIT_INST; h++) {
        uint64_t S = hits[h] - 12 - m0->voff - (uint64_t)m0->first * m0->stride;
        int ok = 0;
        for (int i = 0; i < fmesh_n; i++) if (fmesh[i].face == face) {
            int here = fit_mesh_here(S, &fmesh[i], 0);
            ok += here;
            if (!here && verbose() && h == 0) {   // which mesh differs, and where (test aid)
                const FitMesh *m = &fmesh[i];
                uint64_t a = S + m->voff + (uint64_t)m->first * m->stride, b = S + m->voff + (uint64_t)m->last * m->stride + m->stride;
                int rd = b > a && range_readable(a, b - a);
                char d[160] = ""; int dn = 0;
                for (int w = 0; rd && w < 2 && dn < 120; w++) {
                    const uint8_t *v = (const uint8_t *)(uintptr_t)(S + m->voff + (uint64_t)(w ? m->last : m->first) * m->stride), *sg = w ? m->sigl : m->sigf;
                    for (uint32_t k = 0; k < m->stride && dn < 120; k++) if (v[k] != sg[k]) dn += snprintf(d + dn, sizeof d - (size_t)dn, " %c%u", w ? 'L' : 'F', k);
                }
                rt_log("avatar beard fit:   mesh %c%d of face %d does not match: readable %d, differing bytes:%s", m->upper ? 'U' : 'D', m->n, face, rd, d);
            }
        }
        rt_log("avatar beard fit: face %d: vertex stream at %#llx (%d of %d style meshes match there)", face, (unsigned long long)S, ok, total);
        if (ok != total) continue;
        for (int i = 0; i < fmesh_n; i++) {
            if (fmesh[i].face != face) continue;
            if (fit_mesh_here(S, &fmesh[i], 1)) fit_capture(&fmesh[i], S);   // untouched here: the originals
            fresh[i].base[fresh[i].n++] = S;
        }
        found++;
    }
    if (found) for (int i = 0; i < fmesh_n; i++) if (fmesh[i].face == face) finst[i] = fresh[i];
    rt_log("avatar beard fit: face %d: %d stream copies found, %d candidates in %llu MiB, %llu ms", face, found, nh, (unsigned long long)(fit_scanned >> 20), (unsigned long long)((now_ns() - t0) / 1000000));
    if (!found) fit_fail_ns[face] = now_ns();
    fit_dirty = 1;
    if (found) fit_scans++;
    fit_scan_done(face, found ? 2 : 3);
}

static void fit_locate(int face) {
    fit_read_manifest();
    if (face < 0 || face > 6 || !fmesh_n || fit_state[face]) return;
    if (__atomic_exchange_n(&scan_busy, 1, __ATOMIC_ACQ_REL)) return;   // another scan runs: this face is looked for on a later tick
    fit_state[face] = 1;
    if (!plat_thread_spawn(fit_scan_fn, (void *)(intptr_t)face, "beard fit scan", 1 << 20)) fit_scan_done(face, 3);
}

// The values: per face, kind and style: [0] the change of the scale factor (0.1 = x1.1), [1..3] the shifts left/right, up/down, back/forward in metres, [4] the tilt in degrees.
typedef struct { int face, upper, n; double v[5]; int dflt; } FitVals;   // dflt: the values are the built-in ones (avatar_beard_fits.inc) and nobody changed them
#define FIT_VALS 400
static FitVals fvals[FIT_VALS];
static int fvals_n, fvals_read, fvals_dirty;
static uint64_t fvals_changed_ns;
#define FIT_HEAD "xcx-facial-hair-fit 1"   // the first line of the file; then one line per fitted style: face, U or D, style number, five values
static const char *fit_path(char *out, size_t cap) {
    const char *dir = rt_config()->profile;
    if (!dir || snprintf(out, cap, "%s/facial-hair-fit.txt", dir) >= (int)cap) return NULL;
    return out;
}
// The built-in fits: how each style sits on a face before the player changes anything (found by comparing it with the face's own facial hair).
static const struct { int face, upper, n; double v[5]; } fit_defaults[] = {
#include "avatar_beard_fits.inc"
    {-1, 0, 0, {0, 0, 0, 0, 0}}
};
static int fit_default_for(int face, int upper, int n) {
    for (int i = 0; fit_defaults[i].face >= 0; i++) if (fit_defaults[i].face == face && fit_defaults[i].upper == upper && fit_defaults[i].n == n) return i;
    return -1;
}
static void fvals_load(void) {
    if (fvals_read) return;
    fvals_read = 1;
    char path[1100] = "";
    FILE *f = fit_path(path, sizeof path) ? fopen(path, "r") : NULL;
    int face, n; char u; double v[5];
    char head[64];
    if (f && (!fgets(head, sizeof head, f) || strcmp(head, FIT_HEAD "\n"))) {   // another version's file is not read
        rt_log("avatar beard fit: %s has no \"%s\" first line, not read", path, FIT_HEAD);
        fclose(f); f = NULL;
    }
    while (f && fvals_n < FIT_VALS && fscanf(f, "%d %c %d %lf %lf %lf %lf %lf", &face, &u, &n, &v[0], &v[1], &v[2], &v[3], &v[4]) == 8) {
        int bad = face < 0 || face > 6 || n < 1 || n > 8 || (u != 'U' && u != 'D');
        for (int i = 0; i < 5; i++) { if (!isfinite(v[i])) bad = 1; else if (v[i] > 100.0) v[i] = 100.0; else if (v[i] < -100.0) v[i] = -100.0; }   // nan and inf are valid to %lf
        if (bad) continue;
        fvals[fvals_n].face = face; fvals[fvals_n].upper = u == 'U'; fvals[fvals_n].n = n; memcpy(fvals[fvals_n].v, v, sizeof v); fvals[fvals_n].dflt = 0; fvals_n++;
    }
    if (f) fclose(f);
    int saved = fvals_n, made = 0;
    for (int i = 0; fit_defaults[i].face >= 0 && fvals_n < FIT_VALS; i++) {   // a style without a saved fit gets the built-in one
        int have = 0;
        for (int k = 0; k < saved && !have; k++) have = fvals[k].face == fit_defaults[i].face && fvals[k].upper == fit_defaults[i].upper && fvals[k].n == fit_defaults[i].n;
        if (have) continue;
        fvals[fvals_n].face = fit_defaults[i].face; fvals[fvals_n].upper = fit_defaults[i].upper; fvals[fvals_n].n = fit_defaults[i].n;
        memcpy(fvals[fvals_n].v, fit_defaults[i].v, sizeof fvals[fvals_n].v); fvals[fvals_n].dflt = 1; fvals_n++; made++;
    }
    rt_log("avatar beard fit: %d saved fits read from %s, %d built-in", saved, path, made);
}
static void fvals_save(void) {
    char path[1100];
    if (!fit_path(path, sizeof path)) return;
    static char buf[FIT_VALS * 96 + 64];   // written whole to a temporary file and renamed: a crash in the middle keeps the old file
    int w = snprintf(buf, sizeof buf, FIT_HEAD "\n");
    for (int i = 0; i < fvals_n; i++) {
        const double *v = fvals[i].v;
        if (fvals[i].dflt) continue;   // the built-in values are not copied into the profile until the player changes them
        if (v[0] == 0 && v[1] == 0 && v[2] == 0 && v[3] == 0 && v[4] == 0 && fit_default_for(fvals[i].face, fvals[i].upper, fvals[i].n) < 0) continue;
        w += snprintf(buf + w, sizeof buf - (size_t)w, "%d %c %d %.4f %.4f %.4f %.4f %.2f\n", fvals[i].face, fvals[i].upper ? 'U' : 'D', fvals[i].n, v[0], v[1], v[2], v[3], v[4]);
    }
    if (!plat_file_write_atomic(path, buf, (size_t)w)) rt_log("avatar beard fit: cannot write %s", path);
    fvals_dirty = 0;
}
static FitVals *fit_slot(int face, int upper, int n, int create) {
    fvals_load();
    for (int i = 0; i < fvals_n; i++) if (fvals[i].face == face && fvals[i].upper == upper && fvals[i].n == n) return &fvals[i];
    if (!create || fvals_n == FIT_VALS) return NULL;
    FitVals *s = &fvals[fvals_n++];
    memset(s, 0, sizeof *s);
    s->face = face; s->upper = upper; s->n = n;
    return s;
}

// The new bytes of every vertex of a style's meshes, in every copy of the stream that was found.
static void fit_write(const FitMesh *m, FitInst *in, const double v[5]) {
    if (!m->orig) return;
    double s = 1.0 + v[0], tr = v[4] * 3.14159265358979323846 / 180.0, cs = cos(tr), sn = sin(tr);
    for (int k = 0; k < in->n; k++) {
        const float *o = m->orig;
        for (uint32_t i = 0; i < m->nidx; i++) {
            uint64_t a = in->base[k] + m->voff + (uint64_t)m->idx[i] * m->stride;
            const float *q = o + (size_t)i * 5;
            double x = (q[0] - m->pivot[0]) * s, y = (q[1] - m->pivot[1]) * s, z = (q[2] - m->pivot[2]) * s;
            double y2 = y * cs - z * sn, z2 = y * sn + z * cs;   // about the left/right axis through the middle of the style
            float p[3] = {(float)(m->pivot[0] + x + v[1]), (float)(m->pivot[1] + y2 + v[2]), (float)(m->pivot[2] + z2 + v[3])};
            memcpy((void *)(uintptr_t)a, p, 12);
            {   // the packed normal (+28) and tangent (+32): four signed bytes, x y z and a sign, turned with the tilt
                uint32_t src[2]; memcpy(src, q + 3, 8);
                for (int w = 0; w < 2; w++) {
                    int8_t b[4]; memcpy(b, &src[w], 4);
                    double ny = b[1] / 127.0, nz = b[2] / 127.0;
                    double ny2 = ny * cs - nz * sn, nz2 = ny * sn + nz * cs;
                    long yy = lround(ny2 * 127.0), zz = lround(nz2 * 127.0);
                    b[1] = (int8_t)(yy > 127 ? 127 : yy < -127 ? -127 : yy); b[2] = (int8_t)(zz > 127 ? 127 : zz < -127 ? -127 : zz);
                    memcpy((void *)(uintptr_t)(a + 28 + 4 * (uint64_t)w), b, 4);
                }
            }
        }
    }
}
static void fit_apply_style(int face, int upper, int n) {
    if (face < 0 || face > 6 || fit_state[face] != 2) return;
    FitVals *fv = fit_slot(face, upper, n, 0);
    static const double zero[5] = {0, 0, 0, 0, 0};
    for (int i = 0; i < fmesh_n; i++) {
        FitMesh *m = &fmesh[i];
        if (m->face == face && m->upper == upper && m->n == n) fit_write(m, &finst[i], fv ? fv->v : zero);
    }
}
static void fit_apply_all(int face) {
    for (int i = 0; i < fmesh_n; i++) {   // every style that has values (a style without any keeps the file's vertices)
        FitMesh *m = &fmesh[i];
        if (m->face != face) continue;
        FitVals *fv = fit_slot(face, m->upper, m->n, 0);
        if (fv && fit_state[face] == 2) fit_write(m, &finst[i], fv->v);
    }
}
// What Modify edits now: the last style picked (still worn), else nothing (the hair).
int avatar_beard_fit_target(void) {
    int f = avatar_beard_face();
    if (f < 0 || (last_kind != KIND_MUSTACHE && last_kind != KIND_BEARD) || !feature_on()) return 0;
    fit_read_manifest();
    if (!fmesh_n) return 0;
    return st[last_kind == KIND_MUSTACHE ? 0 : 1] ? last_kind : 0;
}
void avatar_beard_fit_to_hair(void) { last_kind = 0; }
double *avatar_beard_fit_values(void) {
    int k = avatar_beard_fit_target();
    if (!k) return NULL;
    int up = k == KIND_MUSTACHE;
    FitVals *fv = fit_slot(avatar_beard_face(), up, (int)st[up ? 0 : 1], 1);
    return fv ? fv->v : NULL;
}
void avatar_beard_fit_title(char *out, size_t cap) {
    int k = avatar_beard_fit_target();
    if (!k) { snprintf(out, cap, "Facial hair"); return; }
    snprintf(out, cap, "%s %u", k == KIND_MUSTACHE ? "Mustache" : "Beard", st[k == KIND_MUSTACHE ? 0 : 1]);
}
int avatar_beard_fit_ready(void) { int f = avatar_beard_face(); return f >= 0 && fit_state[f] == 2; }
void avatar_beard_fit_changed(void) {   // a value of the target changed (the Modify window runs on a helper thread): the UI update moves the vertices, the file is written a moment later
    int k = avatar_beard_fit_target(), f = avatar_beard_face();
    if (!k || f < 0) return;
    fit_locate(f);
    if (verbose()) { const double *v = avatar_beard_fit_values(); if (v) rt_log("avatar beard fit: %s %u of face %d: scale %.3f, x %.1f, y %.1f, z %.1f cm, tilt %.0f deg (vertices %s)", k == KIND_MUSTACHE ? "Mustache" : "Beard", st[k == KIND_MUSTACHE ? 0 : 1], f, 1.0 + v[0], v[1] * 100, v[2] * 100, v[3] * 100, v[4], fit_state[f] == 2 ? "found" : "not found yet"); }
    if (fit_dirty != 1) fit_dirty = 2;
    { FitVals *fv = fit_slot(f, k == KIND_MUSTACHE, (int)st[k == KIND_MUSTACHE ? 0 : 1], 0); if (fv) fv->dflt = 0; }   // changed by the player: it is kept in the profile now
    fvals_dirty = 1; fvals_changed_ns = now_ns();
}

// Once per UI update: the creator's avatar is looked for when its head has fits or Modify is about to open, the saved fits go onto it, the file is written.
static void fit_tick(void) {
    static unsigned n; n++;
    int f = avatar_beard_face();
    if (f >= 0 && (n % 30) == 0) {
        fit_read_manifest();
        fvals_load();
        if (fit_state[f] == 2) {   // the head may have been built anew (another preset, back from the base selection): its stream is somewhere else
            int first = -1;
            for (int i = 0; i < fmesh_n && first < 0; i++) if (fmesh[i].face == f && finst[i].n) first = i;
            // the first copy still has the style mesh (its weight words and texture coordinates), and every half minute or so the memory is looked through again for copies
            // (a copy that was freed and one that was made later cannot be told apart from here)
            if (first >= 0 && (!fit_mesh_here(finst[first].base[0], &fmesh[first], 0) || (n % 1800) == 0)) {
                rt_log("avatar beard fit: looking for the vertex stream of face %d again", f);
                fit_state[f] = 0;
            }
        }
        int has = 0;
        for (int i = 0; i < fvals_n; i++) has |= fvals[i].face == f;
        if (fit_state[f] == 0 && (has || avatar_beard_fit_target())) fit_locate(f);
    }
    if (f >= 0 && fit_state[f] == 3 && now_ns() - fit_fail_ns[f] > 3000000000ull) fit_state[f] = 0;   // the head may not have been loaded yet: look again
    {   // XCX_BEARD_FITTEST="scale change,x,y,z,tilt" (metres, degrees): every style that is shown gets these values (a test aid, not kept)
        const char *e = TEST_HOOKS_ON() ? test_key("XCX_BEARD_FITTEST") : NULL;   // per UI update: no lookup unless the test hooks are on
        static uint32_t done[2]; static int done_face = -1;
        double t[5];
        if (e && f >= 0 && sscanf(e, "%lf,%lf,%lf,%lf,%lf", &t[0], &t[1], &t[2], &t[3], &t[4]) == 5) {
            if (done_face != f) { done_face = f; done[0] = done[1] = 0; }
            for (int i = 0; i < 2; i++) {
                uint32_t sn = eff(i);
                if (sn && sn != done[i] && fit_state[f] == 2) {
                    FitVals *fv = fit_slot(f, i == 0, (int)sn, 1);
                    if (fv) { memcpy(fv->v, t, sizeof t); fit_apply_style(f, i == 0, (int)sn); done[i] = sn; rt_log("avatar beard fit: test values on %s %u of face %d", i == 0 ? "Mustache" : "Beard", sn, f); }
                } else if (sn && fit_state[f] == 0) fit_locate(f);
            }
        }
    }
    if (fit_dirty && f >= 0 && fit_state[f] == 2) {
        int how = fit_dirty;
        fit_dirty = 0;
        int k = avatar_beard_fit_target();
        if (how == 2 && k) { fit_apply_style(f, k == KIND_MUSTACHE, (int)st[k == KIND_MUSTACHE ? 0 : 1]); shot_request(); }
        else fit_apply_all(f);
    }
    if (fvals_dirty && now_ns() - fvals_changed_ns > 1000000000ull) fvals_save();
}

// ---- the fit in the field
// The creator moves the vertices of the picked style in the head's vertex stream (above). The player's own model in the field wears the same style on the same head file, so
// its copy of the stream gets the same values: the component hook (which knows the model is the player's and what the sidecar says it wears) publishes the face and the
// picks, and a per-frame call (avatar_beard_field_update, from rt_frame_presented) finds the stream, puts the fit of the picked styles on it, and does it again after the
// model was built anew (a zone change, a Skell, a loading screen) or the stream moved. The values are the creator's (facial-hair-fit.txt, per face, kind and style): what the
// player sees in the creator for this avatar is what the field wears, and they are read from the file again by every start.
static volatile int ff_face = -1;            // the face of the player's model (from the sidecar line), -1 until the component hook saw it
static volatile uint32_t ff_pick[2];         // its picks: [0] Mustache, [1] Beard
static volatile unsigned ff_gen = 1;         // counts the times the picks, the face or the model changed
static uint64_t ff_ctl;                      // the controller the last request came from
static unsigned ff_applied_gen, ff_applied_scan;
static unsigned ff_check_tick;
static void field_fit_publish(uint64_t ctl) {
    int face = fst_face;
    if (face < 0 || face > 6) {
        static int logged;
        if (verbose() && !logged++) rt_log("avatar beard fit: the sidecar line of the player has no face (written by an older version): the field keeps the built-in fit until the creator loads the record again");
        ff_face = -1;
        return;
    }
    if (ctl != ff_ctl || face != ff_face || fst[0] != ff_pick[0] || fst[1] != ff_pick[1]) {
        ff_ctl = ctl; ff_pick[0] = fst[0]; ff_pick[1] = fst[1]; ff_face = face;
        ff_gen++;
        if (verbose()) rt_log("avatar beard fit: the player's model %#llx: face %d, Mustache %u, Beard %u (request %u)", (unsigned long long)ctl, face, fst[0], fst[1], ff_gen);
    }
}
// Whether the copy of the stream at S still holds the mesh: its range is committed now, and the bytes that an edit leaves alone are the file's.
static int copy_alive(uint64_t S, const FitMesh *m) {
    uint64_t a = S + m->voff + (uint64_t)m->first * m->stride, b = S + m->voff + (uint64_t)m->last * m->stride + m->stride;
    if (b <= a || !span_readable(a, b - a)) return 0;
    return fit_same_vertex(S, m, m->first, m->sigf, 0) && fit_same_vertex(S, m, m->last, m->sigl, 0);
}
// Drops the copies that went away (a model that was freed); 0 when some mesh of the face has none left.
static int field_copies(int face) {
    int ok = 1;
    for (int i = 0; i < fmesh_n; i++) {
        if (fmesh[i].face != face) continue;
        FitInst *in = &finst[i];
        int k = 0;
        for (int j = 0; j < in->n; j++) if (copy_alive(in->base[j], &fmesh[i])) in->base[k++] = in->base[j];
        in->n = k;
        if (!k) ok = 0;
    }
    return ok;
}
void avatar_beard_field_update(void) {
    int face = ff_face;
    if (face < 0 || face > 6) return;
    static unsigned n; n++;
    if (n % 20) return;   // a few times a second
    if (!feature_on() || creator_shown() || scan_busy) return;
    if (TEST_HOOKS_ON() && test_key("XCX_BEARD_FIELDFIT_OFF")) return;   // a control for the pictures: the field keeps the file's placement
    fit_read_manifest();
    if (!fmesh_n) return;
    fvals_load();
    int state = fit_state[face];
    if (state == 3 && now_ns() - fit_fail_ns[face] > 3000000000ull) { fit_state[face] = state = 0; }   // the head may not have been loaded yet: look again
    if (state == 2) {
        if (!field_copies(face)) {   // the stream moved or went away: look for it again
            if (verbose()) rt_log("avatar beard fit: the vertex stream of face %d is gone from where it was, looking again", face);
            fit_state[face] = state = 0;
        }
    }
    if (state == 0) { fit_locate(face); return; }
    if (state != 2) return;
    if (ff_applied_gen == ff_gen && ff_applied_scan == fit_scans) return;
    ff_applied_gen = ff_gen; ff_applied_scan = fit_scans;
    for (int i = 0; i < 2; i++) {
        uint32_t sn = ff_pick[i];
        if (!sn) continue;
        fit_apply_style(face, i == 0, (int)sn);
        FitVals *fv = fit_slot(face, i == 0, (int)sn, 0);
        if (fv) rt_log("avatar beard fit: the player's %s %u (face %d) put on the stream: scale %.3f, x %.1f, y %.1f, z %.1f cm, tilt %.0f deg", i == 0 ? "Mustache" : "Beard", sn, face, 1.0 + fv->v[0], fv->v[1] * 100, fv->v[2] * 100, fv->v[3] * 100, fv->v[4]);
        else rt_log("avatar beard fit: the player's %s %u (face %d) put on the stream: no values, the file's own placement", i == 0 ? "Mustache" : "Beard", sn, face);
    }
}

// ---- the UI update
static void shot_request(void);
static uint32_t cat_kind(uint64_t ui) {
    uint64_t w = LD64(ui + UI_CATS);
    if (!w) return 0;
    uint64_t b = LD64(w + 0x498), e = LD64(w + 0x4a0);
    uint32_t idx = LD32(ui + UI_CATEGORY);
    if (e <= b || (e - b) % 36 || (uint64_t)(idx + 1) * 36 > e - b) return 0;
    return LD16(b + (uint64_t)idx * 36 + 0xa);
}
static int grid_items(uint64_t ui) {
    uint64_t g = LD64(ui + UI_GRID);
    if (!g) return 0;
    uint64_t b = LD64(g + 0x850), e = LD64(g + 0x858);
    return e > b && (e - b) % 12 == 0 ? (int)((e - b) / 12) : 0;
}

static void tick_body(Cpu *c);
static void thumb_sync(void);
void avatar_beard_tick(Cpu *c) { uint64_t t0 = bperf_begin(); tick_body(c); thumb_sync(); bperf_end(PF_TICK, t0); }
static void tick_body(Cpu *c) {
    uint64_t ui = c->x[0];
    if (!ui || !feature_on()) return;
    static unsigned ticks;
    ticks++;
    if (!b_ui || b_ui != ui) { b_ui = ui; rt_log("avatar beard: the creator's UI is %#llx", (unsigned long long)ui); }
    tick_seen = (unsigned)frame_step_ticks();
    uint32_t tab = LD16(ui + UI_TAB);
    if (tab < 3) preset_pending = 1;
    if (tab < 3) {   // back at the base or gender selection: the picks belong to the avatar that was left
        if (st[0] || st[1] || have_rec) rt_log("avatar beard: back at the base selection (tab %u): the picks are cleared", tab);
        st[0] = st[1] = 0; have_rec = 0; hov[0] = hov[1] = -1; mine_n = 0; last_key = 0; last_kind = 0;
        return;
    }
    if (face_of(ui) > 6) { hov[0] = hov[1] = -1; return; }
    styled_ctl = creator_ctl(ui);
    // The words at UI +0x714 / +0x718 are what the game builds the Mustache and Beard grids from: their check mark and cursor go to the item the word names. The record
    // loader collapses them to 0 or 1 on every apply, and while the cursor is over an item (a preview) they are not put back, so after a pick the next build of the grid
    // read "1" and the check and highlight jumped to item 1. They always carry the picked item.
    if (LD32(ui + UI_MUSTACHE) != st[0]) ST32(ui + UI_MUSTACHE, st[0]);
    if (LD32(ui + UI_BEARD) != st[1]) ST32(ui + UI_BEARD, st[1]);
    fit_tick();
    int h[2] = {-1, -1};
    static int grid_focused, cursor_fixes;   // the Mustache or Beard grid had the focus on the last tick; ticks left to put its cursor on the worn style
    int on_grid = 0;
    if (tab == 5 && LD32(ui + UI_FOCUS) == 1) {
        uint32_t kind = cat_kind(ui);
        if (kind == KIND_MUSTACHE || kind == KIND_BEARD) {
            uint64_t g = LD64(ui + UI_GRID);
            int cur = (int)LD32(g + 0xc), n = grid_items(ui);
            on_grid = 1;
            if (!grid_focused) cursor_fixes = 4;
            if (cursor_fixes > 0) {
                // the game opens the grid with the cursor on item 1 when anything is worn (its own list has two items); it belongs on the style that is worn
                cursor_fixes--;
                uint32_t want = st[kind == KIND_BEARD];
                if (want > 0 && (int)want < n && cur != (int)want) { ST32(g + 0xc, want); cur = (int)want; }
            }
            if (cur >= 0 && cur < n) h[kind == KIND_BEARD] = cur;
        }
    }
    grid_focused = on_grid;
    if (verbose()) {
        static uint32_t l_tab = ~0u, l_cat = ~0u, l_focus = ~0u, l_cur = ~0u; static uint64_t l_ctl;
        uint64_t g = LD64(ui + UI_GRID);
        uint32_t cat = LD32(ui + UI_CATEGORY), fo = LD32(ui + UI_FOCUS), cur = g ? LD32(g + 0xc) : 0;
        if (tab != l_tab || cat != l_cat || fo != l_focus || cur != l_cur || styled_ctl != l_ctl) {
            l_tab = tab; l_cat = cat; l_focus = fo; l_cur = cur; l_ctl = styled_ctl;
            rt_log("avatar beard: ui tab %u category %u (kind %u) focus %u grid cursor %u of %d, creator controller %#llx", tab, cat, cat_kind(ui), fo, cur, grid_items(ui), (unsigned long long)styled_ctl);
        }
    }
    hov[0] = h[0]; hov[1] = h[1];
    // Changing the hairstyle (or the hair's colours) makes the game build the creator's avatar again, with a new controller: its first run of the facial-hair loop
    // came before this update knew the controller, so it switched every numbered style off, and nothing runs the loop again while the picks stay the same. A new
    // controller therefore counts as "the avatar draws something else" and gets the loop run again.
    static uint64_t last_styled;
    if (styled_ctl && styled_ctl != last_styled) {
        last_styled = styled_ctl;
        shown[0] = shown[1] = ~0u;
    }
    if (eff(0) != shown[0] || eff(1) != shown[1]) {   // the avatar draws something else now: its controller runs the loop again
        shown[0] = eff(0); shown[1] = eff(1);
        if (styled_ctl) ST32(styled_ctl + 0x2c0, LD32(styled_ctl + 0x2c0) | 4);
        if (verbose()) rt_log("avatar beard: the avatar is to draw Mustache %u, Beard %u (picked %u, %u; cursor %d, %d)", shown[0], shown[1], st[0], st[1], hov[0], hov[1]);
        shot_request();
    }
}

// ---- native icons
//
// The styles' pictures are real icons of the game's own hair icon sheet, so the game draws, dims, fades and frames them like any other icon (an overlay drawn over the
// game's own icon let that icon show through whenever the game faded or covered the cell: docs/character-creator-beards.md, "Native icons").
//
// How the game draws a grid item (the item-icon setter main+0x5ac2b0): the item is {u16 kind, u32 row, u16 flags}; the kind picks the icon kind (the pairs 1..10 map to
// themselves), and a Mustache (7) or Beard (8) item's row is read as an id of that kind's icon table (MNU_AvrIconMoustacheList, MNU_AvrIconBeardList: two rows each, a
// sheet of two cells each), while a hair item (kind 5) goes through the hair row's icon id to the hair icon table. Three hooks send the style items to the hair route: the icon
// kind of an item with a virtual row id (VROW and up) becomes 5, the icon id reader answers the virtual row itself, and the cell lookup (main+0x546aec) answers the cell of
// that virtual id. The male hair sheet (1664 x 416, 64 cells of 104 texels) has five blank cells (59 to 63), and the last one holds the story characters' hairstyle icons (runtime/avatar_hair.c);
// the Mustache and Beard grids together need twelve, so eight of their styles borrow hair icons (58, 57, 56 ... in turn: the first eight that are not the worn hairstyle's, which the Style row shows)
// for as long as the grid is on show. avatar_icon_patch (runtime/avatar_hair.c) paints the cells whenever the sheet is uploaded, and the grid's switch to or from
// these cells raises the sheet's generation so that it is uploaded again before the frame that shows it is drawn. Item 0 ("none") keeps the game's icon.
#define N_NAT 12                 // the Mustache's 4 styles, then the Beard's 8: both sets are painted whenever either grid is on show, so that going from one grid to the other changes no cell
static const uint8_t nat_free[4] = {59, 60, 61, 62};   // cell 63 holds the story characters' icons (runtime/avatar_hair.c)
static const uint8_t nat_lend[9] = {58, 57, 56, 55, 54, 53, 52, 51, 50};
static PlatMutex nat_lock = PLAT_MUTEX_INIT;
static struct { int on, face; uint8_t cell[N_NAT + 1]; } nat;   // cell[1..4] the Mustache styles' cells, cell[5..12] the Beard styles' (cell[0] unused)
static uint8_t *atlas;           // the picture file (see avatar_beard_icons_path): the pixels, after its 16 byte header
static uint32_t at_tile, at_cols, at_rows;
static int atlas_state;          // 0 not tried, 1 loaded, -1 none

static int atlas_load(void) {
    if (atlas_state) return atlas_state > 0;
    atlas_state = -1;
    const char *path = avatar_beard_icons_path();
    uint64_t size = 0;
    uint8_t *f = path ? plat_file_read(path, &size) : NULL;
    if (!f) return 0;
    uint32_t hd[4] = {0, 0, 0, 0};
    if (size >= 16) memcpy(hd, f, sizeof hd);
    uint32_t tile = hd[1], cols = hd[2], rows = hd[3];
    if (size < 16 || memcmp(f, "XFIC", 4) || !tile || tile > 1024 || cols < 12 || rows < 7 || size < 16 + (uint64_t)tile * tile * 4 * cols * rows) { free(f); return 0; }
    atlas = f; at_tile = tile; at_cols = cols; at_rows = rows;
    atlas_state = 1;
    rt_log("avatar beard: the picture file %s is read (tile %u, %u x %u pictures): the grids' icons are native", path, tile, cols, rows);
    return 1;
}
static int native_ready(void) { return feature_on() && atlas_load(); }
int avatar_beard_native_possible(void) { return atlas_load(); }

// The cells of the styles on the male sheet: the four blank ones that are left, then the first lent ones that are not the worn hairstyle's (the Style row shows that one).
static void nat_assign(uint8_t cell[N_NAT + 1]) {
    int worn = avatar_hair_worn_cell(), k = 0, all[N_NAT];
    for (int i = 0; i < 4; i++) all[k++] = nat_free[i];
    for (int i = 0; i < 9 && k < N_NAT; i++)
        if (nat_lend[i] != worn) all[k++] = nat_lend[i];
    cell[0] = 0;
    for (int i = 0; i < N_NAT; i++) cell[1 + i] = (uint8_t)all[i];
}
static void nat_on(void) {
    if (!b_ui) return;
    int face = (int)face_of(b_ui);
    uint8_t cell[N_NAT + 1];
    nat_assign(cell);
    int change;
    plat_mutex_lock(&nat_lock);
    change = !nat.on || nat.face != face || memcmp(nat.cell, cell, sizeof cell);
    if (change) { nat.on = 1; nat.face = face; memcpy(nat.cell, cell, sizeof cell); }
    plat_mutex_unlock(&nat_lock);
    if (change) {
        avatar_icon_changed();
        if (verbose()) rt_log("avatar beard: native icons on for face %d (Mustache cells %u %u %u %u, Beard cells %u %u %u %u %u %u %u %u)", face, cell[1], cell[2], cell[3], cell[4], cell[5], cell[6], cell[7], cell[8], cell[9], cell[10], cell[11], cell[12]);
    }
}
static void nat_off(void) {
    int change;
    plat_mutex_lock(&nat_lock);
    change = nat.on;
    nat.on = 0;
    plat_mutex_unlock(&nat_lock);
    if (change) {
        avatar_icon_changed();
        if (verbose()) rt_log("avatar beard: native icons off");
    }
}

// Hook after the item-icon setter's load of the icon kind: x22 is the kind the pair table gave (the same as the item's kind for the Mustache and Beard grids).
// The cell's sub-pane for an icon kind is chosen by the kind and the item's flags word (+8), which the hair grid's builder fills from the avatar's gender and the Mustache and
// Beard builders from another word of the creator; a style item drawn from the hair sheet takes the flags the hair items carry (noted when the hair grid is built).
static uint32_t hair_flags = ~0u;
uint64_t avatar_beard_iconkind(uint32_t kind, uint64_t item, uint32_t cur) {
    if (kind == 5) {   // the hair grid is built: the sheet shows hair again
        // the avatar's own gender word (the hair grid's items of the other gender carry the other one, runtime/avatar_hair.c, avatar_hair_items)
        uint32_t wf = b_ui ? LD32(b_ui + 0x6d0) & 0xffffu : LD16(item + 8);
        if (hair_flags != wf && verbose()) rt_log("avatar beard: the hair items carry flags %u", wf);
        hair_flags = wf;
        nat_off();
        return cur;
    }
    uint32_t row = LD32(item + 4);
    if ((kind == 7 || kind == 8) && row >= VROW && row < VROW_END && native_ready() && hair_flags != ~0u) {
        ST16(item + 8, hair_flags);
        nat_on();
        return 5;   // the hair icon kind: the setter then reads the row as an icon id of the hair icon table and asks the cell lookup
    }
    return cur;
}
// Entry hook of the hair row's icon id reader (called through avatar_hair_iconid, runtime/avatar_hair.c): x0 = the row's struct, whose first word is the row. A style item's
// virtual row is its own icon id (the cell lookup below knows it); returns 1 when it answered.
int avatar_beard_iconid(Cpu *c) {
    uint64_t s = c->x[0];
    if (!s) return 0;
    uint32_t row = LD32(s);
    if (row < VROW || row >= VROW_END) return 0;
    c->x[0] = row;
    return 1;
}
// Entry hook of the cell lookup: x0 = {u32 id, u16 kind}. A virtual id of the hair icon kind (5) answers its style's cell (x0) and returns 1.
int avatar_beard_iconno(Cpu *c) {
    uint64_t s = c->x[0];
    if (!s) return 0;
    uint32_t id = LD32(s);
    if (LD16(s + 4) == 5) {   // a story character's hairstyle: the virtual sprite index of its slot (runtime/avatar_hair.c)
        uint32_t cell = avatar_hair_story_cell(id);
        if (cell) { c->x[0] = cell; return 1; }
    }
    if (LD16(s + 4) != 5 || id < VROW || id >= VROW_END) return 0;
    uint32_t n = id & 0xff, beard = (id >> 8) & 1;   // the cell of the style: Mustache styles 1 to 4 are entries 1 to 4, Beard styles 1 to 8 entries 5 to 12
    uint32_t cell = 0;
    plat_mutex_lock(&nat_lock);
    if (n >= 1 && n <= (beard ? 8u : 4u)) cell = nat.cell[beard ? 4 + n : n];
    plat_mutex_unlock(&nat_lock);
    c->x[0] = cell;
    return 1;
}

// ---- the picture of a cell: the face's picture of the style, resampled to the cell (the game's cell frame, check mark and cursor frame
// are the game's own), then BC7 mode 6 blocks. No number is drawn into the picture.
static void cell_pic(uint8_t *out, int sz, int face, int kind, int style) {
    uint32_t col = kind ? 3u + (uint32_t)style : (uint32_t)style - 1u;
    const uint8_t *src = atlas + 16 + ((size_t)face * at_tile * at_cols + col) * at_tile * 4;   // row face, column col; lines are at_cols * at_tile pixels
    size_t line = (size_t)at_cols * at_tile * 4;
    float k = (float)at_tile / (float)sz;
    for (int y = 0; y < sz; y++)
        for (int x = 0; x < sz; x++) {
            float y0 = (float)y * k, y1 = y0 + k, x0 = (float)x * k, x1 = x0 + k, acc[3] = {0, 0, 0}, wsum = 0;
            for (int sy = (int)y0; sy < (int)ceilf(y1) && (uint32_t)sy < at_tile; sy++) {
                float wy = fminf(y1, (float)(sy + 1)) - fmaxf(y0, (float)sy);
                for (int sx = (int)x0; sx < (int)ceilf(x1) && (uint32_t)sx < at_tile; sx++) {
                    float w = wy * (fminf(x1, (float)(sx + 1)) - fmaxf(x0, (float)sx));
                    const uint8_t *q = src + (size_t)sy * line + (size_t)sx * 4;
                    float a = q[3] / 255.f;
                    acc[0] += w * (q[0] * a + 14 * (1 - a)); acc[1] += w * (q[1] * a + 20 * (1 - a)); acc[2] += w * (q[2] * a + 28 * (1 - a));
                    wsum += w;
                }
            }
            uint8_t *o = out + ((size_t)y * (size_t)sz + (size_t)x) * 4;
            for (int c = 0; c < 3; c++) o[c] = (uint8_t)(wsum > 0 ? acc[c] / wsum + 0.5f : 0);
            o[3] = 255;
        }
}

static const float bc7_w[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
// One BC7 mode 6 block (7 bit endpoints with the p-bit set, 4 bit indices, opaque) from 16 RGB pixels: the endpoints lie on the pixels' principal axis.
static void bc7_fit(uint8_t *out, const uint8_t px[16][4]) {
    float m[3] = {0, 0, 0};
    for (int i = 0; i < 16; i++) for (int c = 0; c < 3; c++) m[c] += px[i][c] / 16.f;
    float cov[3][3] = {{0}};
    for (int i = 0; i < 16; i++)
        for (int a = 0; a < 3; a++) for (int b = 0; b < 3; b++) cov[a][b] += (px[i][a] - m[a]) * (px[i][b] - m[b]);
    float ax[3] = {0.57f, 0.58f, 0.58f};
    for (int it = 0; it < 6; it++) {
        float nx[3];
        for (int a = 0; a < 3; a++) nx[a] = cov[a][0] * ax[0] + cov[a][1] * ax[1] + cov[a][2] * ax[2];
        float len = sqrtf(nx[0] * nx[0] + nx[1] * nx[1] + nx[2] * nx[2]);
        if (len < 1e-3f) break;
        for (int a = 0; a < 3; a++) ax[a] = nx[a] / len;
    }
    float tmin = 1e9f, tmax = -1e9f;
    for (int i = 0; i < 16; i++) {
        float t = (px[i][0] - m[0]) * ax[0] + (px[i][1] - m[1]) * ax[1] + (px[i][2] - m[2]) * ax[2];
        if (t < tmin) tmin = t;
        if (t > tmax) tmax = t;
    }
    int q[2][3];
    float e[2][3];
    for (int c = 0; c < 3; c++) {
        float lo = m[c] + ax[c] * tmin, hi = m[c] + ax[c] * tmax;
        lo = fminf(fmaxf(lo, 0.f), 255.f); hi = fminf(fmaxf(hi, 0.f), 255.f);
        q[0][c] = (int)fminf(fmaxf(floorf((lo - 1.f) / 2.f + 0.5f), 0.f), 127.f);
        q[1][c] = (int)fminf(fmaxf(floorf((hi - 1.f) / 2.f + 0.5f), 0.f), 127.f);
        e[0][c] = (float)(q[0][c] * 2 + 1); e[1][c] = (float)(q[1][c] * 2 + 1);
    }
    float d[3] = {e[1][0] - e[0][0], e[1][1] - e[0][1], e[1][2] - e[0][2]}, dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    int idx[16];
    for (int i = 0; i < 16; i++) {
        float t = dd > 1e-3f ? ((px[i][0] - e[0][0]) * d[0] + (px[i][1] - e[0][1]) * d[1] + (px[i][2] - e[0][2]) * d[2]) / dd : 0.f;
        t = fminf(fmaxf(t, 0.f), 1.f);
        int best = 0;
        float bd = 1e9f;
        for (int k = 0; k < 16; k++) { float dk = fabsf(t - bc7_w[k] / 64.f); if (dk < bd) { bd = dk; best = k; } }
        idx[i] = best;
    }
    if (idx[0] > 7) {   // the first pixel's index has three bits: swap the endpoints
        for (int c = 0; c < 3; c++) { int t = q[0][c]; q[0][c] = q[1][c]; q[1][c] = t; }
        for (int i = 0; i < 16; i++) idx[i] = 15 - idx[i];
    }
    unsigned __int128 v = (unsigned __int128)1 << 6;
    unsigned ep[8] = {(unsigned)q[0][0], (unsigned)q[1][0], (unsigned)q[0][1], (unsigned)q[1][1], (unsigned)q[0][2], (unsigned)q[1][2], 127, 127};
    for (int i = 0; i < 8; i++) v |= (unsigned __int128)ep[i] << (7 + 7 * i);
    v |= (unsigned __int128)3 << 63;   // both p-bits
    v |= (unsigned __int128)idx[0] << 65;
    for (int p = 1; p < 16; p++) v |= (unsigned __int128)idx[p] << (68 + 4 * (p - 1));
    for (int i = 0; i < 16; i++) out[i] = (uint8_t)(v >> (8 * i));
}

// One cell of an icon sheet from a square RGBA picture: BC7 blocks of 4 x 4 texels, the cell cb blocks wide at block (x0, y0).
static void paint_cell(uint8_t *dst, uint32_t rb, uint32_t rows, uint32_t x0, uint32_t y0, uint32_t cb, const uint8_t *pic, int sz) {
    if ((x0 + cb) * 16 > rb || y0 + cb > rows) return;
    for (uint32_t by = 0; by < cb; by++)
        for (uint32_t bx = 0; bx < cb; bx++) {
            uint8_t blk[16][4];
            for (int py = 0; py < 4; py++)
                for (int pxl = 0; pxl < 4; pxl++) memcpy(blk[py * 4 + pxl], pic + ((size_t)(by * 4 + (uint32_t)py) * (size_t)sz + (size_t)(bx * 4 + (uint32_t)pxl)) * 4, 4);
            bc7_fit(dst + (size_t)(y0 + by) * rb + (size_t)(x0 + bx) * 16, blk);
        }
}

// Called by the sheet's upload (avatar_icon_patch, runtime/avatar_hair.c) for level 0 and 1 of the male icon sheet: paints the cells of the styles on show.
void avatar_beard_icon_paint(uint8_t *dst, uint32_t rb, uint32_t rows, unsigned level) {
    if (level > 1 || atlas_state <= 0) return;
    int on, face;
    uint8_t cell[N_NAT + 1];
    plat_mutex_lock(&nat_lock);
    on = nat.on; face = nat.face;
    memcpy(cell, nat.cell, sizeof cell);
    plat_mutex_unlock(&nat_lock);
    if (!on || face < 0 || face >= (int)at_rows) return;
    if (verbose()) rt_log("avatar beard: native icons painted on the sheet (level %u, face %d)", level, face);
    int sz = level ? 52 : 104;
    uint32_t cb = (uint32_t)sz / 4;
    uint8_t *pic = malloc((size_t)sz * (size_t)sz * 4);
    if (!pic) return;
    for (int e = 1; e <= N_NAT; e++) {
        int kind = e > 4, n = kind ? e - 4 : e;
        cell_pic(pic, sz, face, kind, n);
        paint_cell(dst, rb, rows, (cell[e] % 16u) * cb, (cell[e] / 16u) * cb, cb, pic, sz);
    }
    free(pic);
}

// ---- the thumbnails of the Mustache and Beard rows of the category list (and of the Modify row, a copy of the row it edits)
//
// The row's item says "icon kind 7 (8), row 1": row 1 of the game's own icon table of that kind, whose sheet (208 x 104, two cells: row 0 a clean chin, row 1 the game's
// sample style) is a texture of its own, so painting it needs no borrowed cell. While a style is picked the second cell shows the face's picture of it (the same picture as in
// the grid), with none picked the clean chin (the first cell); the hair row works alike (its thumbnail is the worn hairstyle's icon). The sheets are told apart by the hash
// of the sheet as the game uploads it (the Moustache sheet and the Beard sheet; the third 208 x 104 sheet is another part's).
// Called by the category list's builder hook (avatar_hair_cats, runtime/avatar_hair.c) with the vector of 36 byte items: the Mustache and Beard items carry the number of the
// picked style + 1 as the row of their icon table (1 with none picked, the clean chin the grids' "none" item shows too; the table has two rows, so 3 or more has no cell). Row 2
// is the sheet's second cell, which only the rows' thumbnails use.
void avatar_beard_cat_items(uint64_t items, uint32_t n) {
    if (!native_ready()) return;
    for (uint32_t i = 0; i < n; i++) {
        uint64_t it = items + (uint64_t)i * 36;
        uint32_t k = LD16(it + 0xa);
        if (k == 8 || k == 9) ST32(it + 4, 2);   // the game puts the picked style's number + 1 here, which has no picture of ours
    }
}
static uint32_t thumb_last[3] = {~0u, ~0u, ~0u};   // the picked Mustache and Beard styles and the face the sheets were last painted for
int avatar_beard_thumb_sheet(uint32_t w, uint32_t h, int bpb, int bw, const uint8_t *dst, uint32_t rb, uint32_t rows) {
    if (w != 208 || h != 104 || bpb != 16 || bw != 4 || !atlas_load() || !feature_on()) return 0;
    uint64_t hash = 1469598103934665603ull;
    for (size_t i = 0, len = (size_t)rb * rows; i < len; i++) hash = (hash ^ dst[i]) * 1099511628211ull;
    return hash == 0x579cf37bdaeda424ull ? 1 : hash == 0x298cff2991a73bbdull ? 2 : 0;
}
void avatar_beard_thumb_paint(int which, uint8_t *dst, uint32_t rb, uint32_t rows, unsigned level) {
    if (level > 1 || which < 1 || which > 2 || !b_ui) return;
    int face = (int)face_of(b_ui), kind = which == 2;
    uint32_t n = st[kind];
    if (verbose()) rt_log("avatar beard: thumbnail sheet %s painted (level %u, style %u, face %d)", kind ? "Beard" : "Moustache", level, n, face);
    if (face < 0 || face >= (int)at_rows) return;
    int sz = level ? 52 : 104;
    uint32_t cb = (uint32_t)sz / 4;
    if (!n) {   // no style: the clean chin (the first cell) in the second cell too
        if (2 * cb * 16 > rb || cb > rows) return;
        for (uint32_t by = 0; by < cb; by++) memcpy(dst + (size_t)by * rb + (size_t)cb * 16, dst + (size_t)by * rb, (size_t)cb * 16);
        return;
    }
    uint8_t *pic = malloc((size_t)sz * (size_t)sz * 4);
    if (!pic) return;
    cell_pic(pic, sz, face, kind, (int)n);
    paint_cell(dst, rb, rows, cb, 0, cb, pic, sz);
    free(pic);
}
// Once per update of the creator (an event, not a draw): the sheets are painted again when the picked styles or the face changed.
static void thumb_sync(void) {
    if (!b_ui || !atlas_load() || !feature_on()) return;
    uint32_t now[3] = {st[0], st[1], face_of(b_ui)};
    if (!memcmp(now, thumb_last, sizeof now)) return;
    memcpy(thumb_last, now, sizeof now);
    avatar_icon_changed();
    if (verbose()) rt_log("avatar beard: the rows' thumbnails follow the picks (Mustache %u, Beard %u, face %u)", now[0], now[1], now[2]);
}

// ---- the overlay
static int labels_core(int *kind, int *cursor, int *checked, int *first_row);
int avatar_beard_labels(int *kind, int *cursor, int *checked, int *first_row) {
    int n = labels_core(kind, cursor, checked, first_row);
    static int had = -1;
    if ((n > 0) != had && verbose()) rt_log("avatar beard: pictures %s (box %d, live %d, tick %u, last update %u)", n > 0 ? "on" : "off", avatar_hair_dialog(), creator_live(), (unsigned)frame_step_ticks(), tick_seen);
    had = n > 0;
    return n;
}
static int labels_core(int *kind, int *cursor, int *checked, int *first_row) {
    if (native_ready()) return 0;   // the pictures are the game's own icons then (native icons): nothing is drawn over them
    if (!b_ui || !creator_shown() || !feature_on() || avatar_hair_modify_open()) return 0;
    uint64_t ui = b_ui;
    if (LD16(ui + UI_TAB) != 5) return 0;
    uint32_t k = cat_kind(ui);
    if (k != KIND_MUSTACHE && k != KIND_BEARD) return 0;
    int n = grid_items(ui);
    if (n < 3) return 0;
    uint64_t g = LD64(ui + UI_GRID);
    *kind = k == KIND_BEARD;
    *cursor = LD32(ui + UI_FOCUS) == 1 ? (int)LD32(g + 0xc) : -1;
    *checked = (int)st[k == KIND_BEARD];
    *first_row = 0;   // the longest grid (9 items) is 3 rows, the grid shows 8 or more: it never scrolls
    {   // test aid: a picture (XCX_BEARD_SHOT) when a confirmation box opens over the grid
        static int dlg_was;
        int dlg = avatar_hair_dialog();
        if (dlg && !dlg_was) shot_request();
        dlg_was = dlg;
    }
    return n;
}

// XCX_BEARD_SHOT=<name>: a picture of the frame, with the overlay on it, a little after the avatar's facial hair changes (test aid).
static char shot_name[96];
static unsigned shot_due;
static int shot_pending, shot_seq;
static void shot_request(void) {
    const char *base = test_key("XCX_BEARD_SHOT");
    if (!base || !*base) return;
    snprintf(shot_name, sizeof shot_name, "%s_%02d_m%u_b%u", base, shot_seq++, shown[0], shown[1]);
    shot_due = (unsigned)frame_step_ticks() + 150;
    shot_pending = 1;
}
const char *avatar_beard_shot_tag(void) {
    if (!shot_pending || (unsigned)frame_step_ticks() < shot_due) return NULL;
    shot_pending = 0;
    return shot_name;
}
