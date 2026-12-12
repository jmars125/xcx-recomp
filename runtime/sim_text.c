// Simulated online's own wording (sim_online.c): the game's online tutorials and squad screens talk about other
// players, servers and an online membership. While Simulated online is on, the game reads a copy of its text file in
// which a few lines are ours instead, written for a new player who learns how the simulated squad works.
//
// Only our sentences live here, keyed by the game's table and row ids; the file itself is made at start-up from the
// player's own copy (the game's archive, or the copy a text mod serves), so nothing of the game's is shipped. The game
// reads its text files once, at start-up; the switch too is read only at start. English for now: other languages keep the game's text.
//
// The text file is a BDAT file: a header, the table offsets, then each table (its own header, columns, hash index,
// rows and last its string table; string cells hold offsets into it). A replaced line is appended to the end of its
// table's string table and the cell points there; the tables after it move down and the offsets follow.
#include "bdat_merge.h"
#include "cfg.h"
#include "host.h"
#include "platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEXT_KEY "bdat/us/common_ms.bdat"
#define TIPS 0xA72ADBD0u      // tips and tutorial pages: one row per page (title rows, page rows)
#define SCREENS 0xD4EE20D2u   // menu and screen text

// Highlight colors as the game's own pages use them.
#define RED "[ST:col p1=red ]"
#define BLUE "[ST:col p1=lightblue ]"

typedef struct { uint32_t table, row; const char *text; } Line;

static const Line lines[] = {
    // Tutorial: Intro to Squads (shown by Connect to Server and Change Squad)
    {TIPS, 693422046u, "Intro to Squads"},
    {TIPS, 1062925838u, "Joining a " RED "squad" BLUE " links you with " RED "BLADEs" BLUE " across Mira.\n"
                        "Your squad shares its tasks and rewards."},
    {TIPS, 1947596136u, "Your squad is simulated on this system.\nNo internet connection is needed."},
    // Tutorial: Squad Tasks, pages 1 and 3 (page 2, where to check them, stays)
    {TIPS, 321346841u, "Squad tasks are small objectives your squad takes on together.\n"
                       "A new set arrives when the last one's time is up. Squad mates\n"
                       "chip in as they work, and your part earns you Material Tickets."},
    {TIPS, 2264848841u, "A squad task icon marks your current tasks' targets.\n"
                        "Everyone in the squad counts toward them,\n"
                        "so clearing all five is a team effort!"},
    // Tutorial: Online Mode and Offline Mode, the membership line
    {TIPS, 2198958457u, "Your squad is simulated on this system,\nso no internet connection is needed."},
    // Squad screen: Quick Assignment's description (the game's own name for the card stays)
    {SCREENS, 3024467750u, "Join a squad of BLADEs from across Mira.\n"
                           "Recommended for players who want\nto enjoy the game at their own pace."},
    // Messages
    {SCREENS, 1549847829u, "Online mode is required to join a squad.\n(You can join a squad at any time from\n"
                           "Main Menu > Online > Connect to Server.)"},
    {SCREENS, 545504484u, "In online mode, your squad and its members\nare simulated on this system. Nothing is\nuploaded or shared."},
};
enum { NLINES = sizeof lines / sizeof *lines };

// The squad screen's messages say what simulated online does with a squad, so while a co-op add-on serves a way into a
// squad (Co-op or Hybrid; docs/sim-online/coop.md) a message about it keeps the game's own words: the options a row
// speaks for (1u << OPT_*), none of which may be another owner's for the row to be written; 0 for lines that aren't
// about the squad screen's cards.
static unsigned card_options(uint32_t table, uint32_t row) {
    if (table != SCREENS) return 0;
    switch (row) {
    case 1549847829u: return 1u << OPT_CONNECT;   // "join a squad from Connect to Server"
    case 545504484u:   // "your squad and its members are simulated": not while an add-on serves a way into a squad
        return 1u << OPT_QUICK | 1u << OPT_FRIENDS | 1u << OPT_CREATE | 1u << OPT_PASSCODE;
    default: return 0;
    }
}

// A card's own line (its name or description), or a Squad Tasks tutorial page, says what simulated online does with
// that card or with squad tasks, so it is written only while that option is ours: the option, 0 for other lines.
static unsigned card_ours(uint32_t table, uint32_t row) {
    if (table == TIPS)   // Intro to Squads' tasks line; Squad Tasks, pages 1 and 3
        return row == 1062925838u || row == 321346841u || row == 2264848841u ? 1u << OPT_TASKS : 0;
    if (table != SCREENS) return 0;
    switch (row) {
    case 3024467750u: return 1u << OPT_QUICK;   // Quick Assignment's description
    default: return 0;
    }
}

// The line is for this run: no card it speaks for is served by an add-on, and the card it describes is ours.
static int for_world(int k) {
    unsigned opts = card_options(lines[k].table, lines[k].row), mine = card_ours(lines[k].table, lines[k].row);
    for (int o = 0; o < OPT_COUNT; o++)
        if ((opts & 1u << o && online_owner(o) == OWN_EXT) || (mine & 1u << o && !sim_owns(o))) return 0;
    return 1;
}

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

// Bytes of a cell of each column type (the BDAT types 1..13).
static int type_size(uint8_t t) {
    static const uint8_t size[14] = {0, 1, 2, 4, 1, 2, 4, 4, 4, 4, 1, 4, 1, 2};
    return t < 14 ? size[t] : -1;
}

// in: one BDAT file; returns a new one with our lines in (malloc'd, size in *outn), *done the lines placed; NULL when
// the file isn't one this reads.
static uint8_t *apply(const uint8_t *in, size_t n, size_t *outn, int *done) {
    *done = 0;
    if (n < 16 || memcmp(in, "BDAT", 4)) return NULL;
    uint32_t count = rd32(in + 8);
    if (16 + 4ull * count > n) return NULL;
    size_t extra = 0;
    for (int i = 0; i < NLINES; i++) extra += for_world(i) ? strlen(lines[i].text) + 1 + 4 : 0;
    uint8_t *out = malloc(n + extra + 4ull * count + 16);
    if (!out) return NULL;
    memcpy(out, in, 16 + 4ull * count);
    size_t o = 16 + 4ull * count;
    unsigned char placed[NLINES] = {0};   // each line goes in once, so a file that repeats a table can't outgrow extra
    for (uint32_t i = 0; i < count; i++) {
        uint32_t start = rd32(in + 16 + 4 * i), end = i + 1 < count ? rd32(in + 20 + 4 * i) : (uint32_t)n;
        if (start < 16 + 4ull * count || start > end || end > n) goto bad;   // tables after the header, in order
        const uint8_t *t = in + start;
        size_t len = end - start;
        wr32(out + 16 + 4 * i, (uint32_t)o);
        int mine = 0;
        uint32_t so = 0, sl = 0;
        if (len >= 48 && !memcmp(t, "BDAT", 4) && rd32(t + 4) == 0x3004) {
            so = rd32(t + 40), sl = rd32(t + 44);
            if ((size_t)so + sl <= len && so + 5 <= len) {
                uint32_t name = rd32(t + so + 1);
                for (int k = 0; k < NLINES; k++) mine |= for_world(k) && lines[k].table == name;
            }
        }
        if (!mine) {
            memcpy(out + o, t, len);
            o += len;
            continue;
        }
        // the table up to the end of its string table, then our lines after it
        uint8_t *nt = out + o;
        memcpy(nt, t, (size_t)so + sl);
        uint32_t cc = rd32(t + 8), rc = rd32(t + 12), co = rd32(t + 24), ro = rd32(t + 32), rl = rd32(t + 36);
        uint32_t name = rd32(t + so + 1), coff = 0, off = 0;
        int scol = -1;
        for (uint32_t c = 0; c < cc && (size_t)co + 3ull * c + 3 <= len; c++) {
            uint8_t ty = t[co + 3 * c];
            if (scol < 0 && (ty == 7 || ty == 11)) scol = (int)c, coff = off;
            int sz = type_size(ty);
            if (sz < 0) goto bad;
            off += (uint32_t)sz;
        }
        int keyed = cc && (size_t)co + 3 <= len && t[co] == 9;   // the first column is the row's id
        uint32_t nsl = sl;
        for (int k = 0; scol >= 0 && keyed && coff + 4 <= rl && k < NLINES; k++) {   // the string cell inside a row
            if (placed[k] || !for_world(k) || lines[k].table != name) continue;
            for (uint32_t r = 0; r < rc && (size_t)ro + (r + 1ull) * rl <= so; r++) {   // rows lie before the strings
                if (rd32(t + ro + (size_t)r * rl) != lines[k].row) continue;
                size_t tl = strlen(lines[k].text) + 1;
                memcpy(nt + so + nsl, lines[k].text, tl);
                wr32(nt + ro + (size_t)r * rl + coff, nsl);
                nsl += (uint32_t)tl;
                placed[k] = 1;
                ++*done;
                break;
            }
        }
        wr32(nt + 44, nsl);
        size_t tlen = (size_t)so + nsl;
        while (tlen % 4) nt[tlen++] = 0;
        o += tlen;
    }
    wr32(out + 12, (uint32_t)o);
    *outn = o;
    return out;
bad:
    free(out);
    return NULL;
}

// key NULL: whether our text file is wanted at all this run.
int sim_text_wanted(const char *key) {
    return (!key || !strcmp(key, TEXT_KEY)) && sim_online_active();   // the switch as the run started
}

// The RomFS mount the game's text file came from: sim_build.c reads the game's other files from the same one.
static char seen_mount[64];
const char *sim_text_mount(void) { return seen_mount[0] ? seen_mount : NULL; }

// The file with our lines, made from base (a host path: a text mod's copy or merge) or, without one, the game's own
// copy from its archive, written to <profile>/sim-online/ and its path copied to out. 0 when it can't be made: the
// caller serves what it would have served anyway.
int sim_text_serve(const char *key, const char *mount, const char *base, char *out, size_t cap) {
    if (mount) snprintf(seen_mount, sizeof seen_mount, "%s", mount);
    const RtConfig *cfg = rt_config();
    if (!cfg || !cfg->profile) return 0;
    uint64_t t0 = plat_now_ms();
    char why[200] = "";
    size_t n = 0;
    uint8_t *data;
    if (base) {
        uint64_t got = 0;
        data = plat_file_read(base, &got);
        n = (size_t)got;
        if (!data) snprintf(why, sizeof why, "the mods' copy can't be read");
    } else {
        data = bdat_game_copy(mount, key, &n, why, sizeof why);
    }
    if (!data) {
        rt_log("sim online: text: %s; the game's text stays", why);
        return 0;
    }
    size_t outn = 0;
    int done = 0;
    uint8_t *patched = apply(data, n, &outn, &done);
    free(data);
    if (!patched) {
        rt_log("sim online: text: %s isn't a text file this reads; the game's text stays", key);
        return 0;
    }
    char dir[1200], file[1300];
    int dw = snprintf(dir, sizeof dir, "%s/sim-online", cfg->profile);
    if (dw < 0 || (size_t)dw >= sizeof dir) {   // a profile path this long: serve what would have been served
        rt_log("sim online: text: the profile path is too long; the game's text stays");
        free(patched);
        return 0;
    }
    plat_file_mkdir_p(dir);
    int w = snprintf(file, sizeof file, "%s/common_ms.bdat", dir);
    int ok = w > 0 && (size_t)w < sizeof file && (size_t)w < cap && plat_file_write_atomic(file, patched, outn);
    free(patched);
    if (!ok) {
        rt_log("sim online: text: %s can't be written; the game's text stays", file);
        return 0;
    }
    strcpy(out, file);
    int want = 0, away = 0;
    for (int k = 0; k < NLINES; k++) want += for_world(k), away += !for_world(k);
    rt_log("sim online: text: %d of %d lines ours in %s (from %s, %llu ms); %d left as the game has them (cards another "
           "owner serves)", done, want, key, base ? "the mods' copy" : "the game's copy",
           (unsigned long long)(plat_now_ms() - t0), away);
    return 1;
}
