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
enum { PF_COMPONENT, PF_CTL, PF_TICK, PF_COUNT };
static uint64_t pf_ns[PF_COUNT], pf_calls[PF_COUNT], pf_last;
static int bperf_on(void) { static int v = -1; if (v < 0) v = cfg_get("XCX_BEARD_PERF") != NULL; return v; }
static uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static uint64_t bperf_begin(void) { return bperf_on() ? now_ns() : 0; }
static void bperf_end(int which, uint64_t t0) {
    if (!t0) return;
    uint64_t t = now_ns();
    pf_ns[which] += t - t0; pf_calls[which]++;
    if (!pf_last) pf_last = t;
    if (t - pf_last > 10000000000ull) {
        rt_log("avatar beard perf (10 s): component %llu calls %llu us, loop %llu calls %llu us, ui update %llu calls %llu us",
               (unsigned long long)pf_calls[PF_COMPONENT], (unsigned long long)(pf_ns[PF_COMPONENT] / 1000), (unsigned long long)pf_calls[PF_CTL], (unsigned long long)(pf_ns[PF_CTL] / 1000),
               (unsigned long long)pf_calls[PF_TICK], (unsigned long long)(pf_ns[PF_TICK] / 1000));
        memset(pf_ns, 0, sizeof pf_ns); memset(pf_calls, 0, sizeof pf_calls); pf_last = t;
    }
}

static int verbose(void) { static int v = -1; if (v < 0) v = cfg_get("XCX_BEARD_TRACE") != NULL; return v; }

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
static struct { uint64_t key; uint8_t st[2]; } side[SIDE_MAX];
static int side_n, side_read;

static const char *side_path(char *out, size_t cap) {
    const char *dir = rt_config()->profile;
    if (!dir || snprintf(out, cap, "%s/facial-hair.txt", dir) >= (int)cap) return NULL;
    return out;
}
// The picture file of the grids' icons (runtime/ui/beard_icons.h), in the profile folder; NULL without one.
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
    unsigned long long k; unsigned a, b;
    while (side_n < SIDE_MAX && fscanf(f, "%llx %u %u", &k, &a, &b) == 3) { side[side_n].key = k; side[side_n].st[0] = (uint8_t)a; side[side_n].st[1] = (uint8_t)b; side_n++; }
    fclose(f);
    rt_log("avatar beard: %d sidecar lines read from %s", side_n, path);
}
static void side_save(void) {
    char path[1100];
    if (!side_path(path, sizeof path)) return;
    FILE *f = fopen(path, "w");
    if (!f) return;
    for (int i = 0; i < side_n; i++) fprintf(f, "%016llx %u %u\n", (unsigned long long)side[i].key, side[i].st[0], side[i].st[1]);
    fclose(f);
}
static int side_find(uint64_t key) { side_load(); for (int i = 0; i < side_n; i++) if (side[i].key == key) return i; return -1; }
static void side_put(uint64_t key, unsigned up, unsigned low) {
    int i = side_find(key);
    if (i < 0) {
        if (!up && !low) return;   // nothing to remember
        if (side_n == SIDE_MAX) { memmove(side, side + 1, sizeof side[0] * (SIDE_MAX - 1)); side_n--; }
        i = side_n++;
        side[i].key = key;
    } else if (side[i].st[0] == up && side[i].st[1] == low) return;
    side[i].st[0] = (uint8_t)up; side[i].st[1] = (uint8_t)low;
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
    side_put(key, st[0], st[1]);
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
        if (keep) { side_put(key, st[0], st[1]); if (st[0] || st[1]) note_mine(key); }
        if (verbose() || k >= 0) rt_log("avatar beard: a record %016llx was loaded (%d bytes differ): sidecar %s, Mustache %u, Beard %u", (unsigned long long)key, diff, k >= 0 ? "has it" : "does not know it", st[0], st[1]);
    }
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
    if (!hovering && !fresh) { side_put(key, st[0], st[1]); if (st[0] || st[1]) note_mine(key); }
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
static uint64_t cur_ctl;       // the controller whose loop is running
static uint64_t styled_ctl;    // the controller that shows picked styles (the creator's avatar), refreshed by the UI update

static void ctl_body(Cpu *c);
void avatar_beard_ctl(Cpu *c) { uint64_t t0 = bperf_begin(); ctl_body(c); bperf_end(PF_CTL, t0); }
static void ctl_body(Cpu *c) {
    cur_ctl = c->x[0];
    if (verbose()) {
        static unsigned n;
        if (n++ < 40) {
            rt_log("avatar beard: facial-hair loop for controller %#llx (flags %#x, dirty %#x; the creator's is %#llx)", (unsigned long long)cur_ctl, LD32(cur_ctl + 0x2bc), LD32(cur_ctl + 0x2c0), (unsigned long long)styled_ctl);
            if (b_ui)   // research: which word of the controller points at the creator's record (values only are compared, nothing is read through them)
                for (uint64_t off = 0; off < 0x900; off += 8) {
                    uint64_t v = LD64(cur_ctl + off);
                    if (v >= b_ui + UI_RECORD - 0x20 && v < b_ui + UI_RECORD + 0x100) rt_log("avatar beard:   controller +%#llx points at the creator's record +%lld", (unsigned long long)off, (long long)(v - b_ui - UI_RECORD));
                }
        }
    }
}

// Which components draw for the controller now: 1 when the creator's avatar and the item picked or under the cursor is n.
static int wanted(const char *nm, int *styled) {
    *styled = 0;
    if (!feature_on() || !creator_live() || !cur_ctl || cur_ctl != styled_ctl) return 0;
    *styled = 1;
    int up, n = style_name(nm, &up);
    return n && (uint32_t)n == eff(up ? 0 : 1);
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

static void component_body(Cpu *c);
void avatar_beard_component(Cpu *c) { uint64_t t0 = bperf_begin(); component_body(c); bperf_end(PF_COMPONENT, t0); }
static void component_body(Cpu *c) {
    const char *mode = getenv("XCX_BEARD_COMPONENTS");
    uint64_t F = c->x[0];
    uint32_t index = (uint32_t)c->x[1];
    if (index > 255) return;
    uint64_t arr = LD64(F + 0x10), entry = arr + (uint64_t)index * 0xb0;
    char text[32];
    if (!gname(entry, text, sizeof text) || strncmp(text, "hige", 4)) return;
    float value;
    memcpy(&value, &c->v[0], sizeof value);
    if (mode && *mode) {
        static unsigned logs;
        if (logs++ < 80) rt_log("avatar beard: component %s index %u value %.3f", text, index, value);
        if (!strcmp(mode, "show")) { value = 1.0f; memcpy(&c->v[0], &value, sizeof value); return; }
    }
    if (!feature_on()) return;
    int styled;
    int want = wanted(text, &styled);
    static int nofix = -1, dump = -1;
    if (nofix < 0) { nofix = cfg_get("XCX_BEARD_NOFIX") != NULL; dump = cfg_get("XCX_BEARD_DUMP") != NULL; }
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
        if ((tag[0] != 'U' && tag[0] != 'D') || face < 0 || stride > 48) continue;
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
            for (unsigned long k = a; k <= b && k < 65536; k++) { if (n == cap) { cap *= 2; idx = realloc(idx, cap * sizeof *idx); if (!idx) break; } idx[n++] = (uint32_t)k; }
            p = *e == ',' ? e + 1 : e;
        }
        if (!idx || !n) { free(idx); continue; }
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
    for (int r = 0; r < scan_nr; r++) if (a >= scan_lo[r] && a + n <= scan_lo[r] + scan_len[r]) return 1;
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
    for (int r = 0; r < nr && nh < maxh; r++) {
        const uint8_t *p = (const uint8_t *)(uintptr_t)lo[r];
        uint64_t words = len[r] / 4;
        for (uint64_t i = 0; i + 4 < words && nh < maxh; i++) {
            uint64_t v; memcpy(&v, p + i * 4, 8);
            if (v == k0 && !memcmp(p + i * 4, key, klen)) hits[nh++] = (uint64_t)(uintptr_t)(p + i * 4);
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

static void fit_scan_fn(void *arg) {
    int face = (int)(intptr_t)arg;
    uint64_t t0 = now_ns();
    int first = -1, total = 0;
    for (int i = 0; i < fmesh_n; i++) if (fmesh[i].face == face) { total++; if (first < 0) first = i; }
    if (first < 0) { fit_state[face] = 3; return; }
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
        for (int i = 0; i < fmesh_n; i++) if (fmesh[i].face == face) ok += fit_mesh_here(S, &fmesh[i], 0);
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
    fit_state[face] = found ? 2 : 3;
    fit_dirty = 1;
}

static void fit_locate(int face) {
    fit_read_manifest();
    if (face < 0 || face > 6 || !fmesh_n || fit_state[face]) return;
    fit_state[face] = 1;
    if (!plat_thread_spawn(fit_scan_fn, (void *)(intptr_t)face, "beard fit scan", 1 << 20)) fit_state[face] = 3;
}

// The values: per face, kind and style: [0] the change of the scale factor (0.1 = x1.1), [1..3] the shifts left/right, up/down, back/forward in metres, [4] the tilt in degrees.
typedef struct { int face, upper, n; double v[5]; int dflt; } FitVals;   // dflt: the values are the built-in ones (avatar_beard_fits.inc) and nobody changed them
#define FIT_VALS 400
static FitVals fvals[FIT_VALS];
static int fvals_n, fvals_read, fvals_dirty;
static uint64_t fvals_changed_ns;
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
    while (f && fvals_n < FIT_VALS && fscanf(f, "%d %c %d %lf %lf %lf %lf %lf", &face, &u, &n, &v[0], &v[1], &v[2], &v[3], &v[4]) == 8) {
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
    FILE *f = fopen(path, "w");
    if (!f) return;
    for (int i = 0; i < fvals_n; i++) {
        const double *v = fvals[i].v;
        if (fvals[i].dflt) continue;   // the built-in values are not copied into the profile until the player changes them
        if (v[0] == 0 && v[1] == 0 && v[2] == 0 && v[3] == 0 && v[4] == 0 && fit_default_for(fvals[i].face, fvals[i].upper, fvals[i].n) < 0) continue;
        fprintf(f, "%d %c %d %.4f %.4f %.4f %.4f %.2f\n", fvals[i].face, fvals[i].upper ? 'U' : 'D', fvals[i].n, v[0], v[1], v[2], v[3], v[4]);
    }
    fclose(f);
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
        const char *e = cfg_get("XCX_BEARD_FITTEST");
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
// that virtual id. The male hair sheet (1664 x 416, 64 cells of 104 texels) has five blank cells (59 to 63);
// a Beard grid needs seven, so its styles 6 and 7 borrow two hair icons (58, 57, 56 in turn: the first two that are not the worn hairstyle's, which the Style row shows)
// for as long as the grid is on show. avatar_icon_patch (runtime/avatar_hair.c) paints the cells whenever the sheet is uploaded, and the grid's switch to or from
// these cells raises the sheet's generation so that it is uploaded again before the frame that shows it is drawn. Item 0 ("none") keeps the game's icon.
#define N_NAT 11                 // the Mustache's 4 styles, then the Beard's 7: both sets are painted whenever either grid is on show, so that going from one grid to the other changes no cell
static const uint8_t nat_free[5] = {59, 60, 61, 62, 63};
static const uint8_t nat_lend[7] = {58, 57, 56, 55, 54, 53, 52};
static PlatMutex nat_lock = PLAT_MUTEX_INIT;
static struct { int on, face; uint8_t cell[N_NAT + 1]; } nat;   // cell[1..4] the Mustache styles' cells, cell[5..11] the Beard styles' (cell[0] unused)
static uint8_t *atlas;           // the picture file (runtime/ui/beard_icons.h): the pixels, after its 16 byte header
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
    if (size < 16 || memcmp(f, "XFIC", 4) || !tile || tile > 1024 || cols < 11 || rows < 7 || size < 16 + (uint64_t)tile * tile * 4 * cols * rows) { free(f); return 0; }
    atlas = f; at_tile = tile; at_cols = cols; at_rows = rows;
    atlas_state = 1;
    rt_log("avatar beard: the picture file %s is read (tile %u, %u x %u pictures): the grids' icons are native", path, tile, cols, rows);
    return 1;
}
static int native_ready(void) { return feature_on() && atlas_load(); }
int avatar_beard_native_possible(void) { return atlas_load(); }

// The cells of the styles on the male sheet: the five blank ones, then the first lent ones that are not the worn hairstyle's (the Style row shows that one).
static void nat_assign(uint8_t cell[N_NAT + 1]) {
    int worn = avatar_hair_worn_cell(), k = 0, all[N_NAT];
    for (int i = 0; i < 5; i++) all[k++] = nat_free[i];
    for (int i = 0; i < 7 && k < N_NAT; i++)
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
        if (verbose()) rt_log("avatar beard: native icons on for face %d (Mustache cells %u %u %u %u, Beard cells %u %u %u %u %u %u %u)", face, cell[1], cell[2], cell[3], cell[4], cell[5], cell[6], cell[7], cell[8], cell[9], cell[10], cell[11]);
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
        if (hair_flags != LD16(item + 8) && verbose()) rt_log("avatar beard: the hair items carry flags %u", (unsigned)LD16(item + 8));
        hair_flags = LD16(item + 8);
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
    if (LD16(s + 4) != 5 || id < VROW || id >= VROW_END) return 0;
    uint32_t n = id & 0xff, beard = (id >> 8) & 1;   // the cell of the style: Mustache styles 1 to 4 are entries 1 to 4, Beard styles 1 to 7 entries 5 to 11
    uint32_t cell = 0;
    plat_mutex_lock(&nat_lock);
    if (n >= 1 && n <= (beard ? 7u : 4u)) cell = nat.cell[beard ? 4 + n : n];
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
    const char *base = cfg_get("XCX_BEARD_SHOT");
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
