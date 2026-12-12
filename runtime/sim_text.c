// Simulated online's own wording (sim_online.c): the game's online tutorials and squad screens talk about other
// players, servers and an online membership. While Simulated online is on, the game reads a copy of its text file in
// which a few lines are ours instead, written for a new player who learns how the simulated squad works.
//
// Only our sentences live here, keyed by the game's table and row ids; the file itself is made at start-up from the
// player's own copy (the game's archive, or the copy a text mod serves), so nothing of the game's is shipped. English
// for now: other languages keep the game's text (and the load's online prompt its two choices: sim_online.c).
//
// The game reads its text file once, at start-up, and keeps it in memory as read. So the file is made in every Online
// mode, with every line that could show in it after the game's own strings and each row's string cell set for the
// mode at start; when the Online mode changes in the run (sim_online.c sim_online_apply), sim_text_refresh points each
// cell in the game's copy at the wording now wanted: four bytes a row, the strings stay where they are. Off and Co-op
// runs show the game's own wording; the load's online prompt (PROMPT lines) is ours in every mode.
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

// ALL: while simulated online is on. PROMPT: the load's online prompt (sim_online.c sim_prompt_answer), in every mode
// while its patch set is on; PROMPT_COOP / PROMPT_NO_COOP by whether a co-op add-on is present.
enum { ALL, PROMPT, PROMPT_COOP, PROMPT_NO_COOP };
typedef struct { uint32_t table, row; const char *text; int kind; } Line;

static const Line lines[] = {
    // Tutorial: Intro to Squads (shown by Connect to Server and Change Squad)
    {TIPS, 693422046u, "Intro to Squads", ALL},
    {TIPS, 1947596136u, "Your squad is simulated on this system.\nNo internet connection is needed.", ALL},
    // Tutorial: Online Mode and Offline Mode, the membership line
    {TIPS, 2198958457u, "Your squad is simulated on this system,\nso no internet connection is needed.", ALL},
    // The load's online prompt: its message, then its choices (the last is the game's Play in Offline Mode). The
    // Co-op (0x140a) and Hybrid (0x140b) rows are ones the DE leaves blank and no code shows.
    {SCREENS, 1549847829u, "How would you like to play?\nSimulated Online gives you a squad on this system.\n"
                           "Co-op plays with your friends.\n(You can change this later in F1 > Game > Online mode.)", PROMPT_COOP},
    {SCREENS, 1549847829u, "How would you like to play?\nSimulated Online gives you a squad on this system.\n"
                           "Co-op needs a co-op add-on.\n(You can change this later in F1 > Game > Online mode.)", PROMPT_NO_COOP},
    {SCREENS, 0x5CCC5C05u, "Simulated Online (Solo)", PROMPT},
    {SCREENS, 0x2B79E083u, "Co-op (Play with Friends)", PROMPT},
    {SCREENS, 0x58FEA5E0u, "Hybrid (Simulated + Friends)", PROMPT},   // only while the Online mode row is Hybrid
    // Squad screen: Quick Assignment's description (the game's own name for the card stays)
    {SCREENS, 3024467750u, "Join a squad of BLADEs from across Mira.\n"
                           "Recommended for players who want\nto enjoy the game at their own pace.", ALL},
    // Messages
    {SCREENS, 545504484u, "In online mode, your squad and its members\nare simulated on this system. Nothing is\nuploaded or shared.", ALL},
};
enum { NLINES = sizeof lines / sizeof *lines };

// The squad screen's messages say what simulated online does with a squad, so while a co-op add-on serves a way into a
// squad (Co-op or Hybrid; docs/sim-online/coop.md) a message about it keeps the game's own words: the options a row
// speaks for (1u << OPT_*), none of which may be another owner's for the row to be written; 0 for lines that aren't
// about the squad screen's cards.
static unsigned card_options(uint32_t table, uint32_t row) {
    if (table != SCREENS) return 0;
    switch (row) {
    case 545504484u:   // "your squad and its members are simulated": not while an add-on serves a way into a squad
        return 1u << OPT_QUICK | 1u << OPT_FRIENDS | 1u << OPT_CREATE | 1u << OPT_PASSCODE;
    default: return 0;
    }
}

// A card's own line (its name or description) says what simulated online does with that card, so it is written only
// while the card is ours: the card's option, 0 for other lines.
static unsigned card_ours(uint32_t table, uint32_t row) {
    if (table != SCREENS) return 0;
    switch (row) {
    case 3024467750u: return 1u << OPT_QUICK;   // Quick Assignment's description
    default: return 0;
    }
}

// The line is for the run as it is now: the prompt's lines while its patch set is on (by whether a co-op add-on is
// present); the others while simulated online is on, no card they speak for is served by an add-on, and the card
// a line describes is ours.
static int for_world(int k) {
    switch (lines[k].kind) {
    case PROMPT: return sim_online_prompt_on();
    case PROMPT_COOP: return sim_online_prompt_on() && online_coop_available();
    case PROMPT_NO_COOP: return sim_online_prompt_on() && !online_coop_available();
    }
    if (!sim_online_active()) return 0;
    unsigned opts = card_options(lines[k].table, lines[k].row), mine = card_ours(lines[k].table, lines[k].row);
    for (int o = 0; o < OPT_COUNT; o++)
        if ((opts & 1u << o && online_owner(o) == OWN_EXT) || (mine & 1u << o && !sim_owns(o))) return 0;
    return 1;
}

// The rows the made file has our lines for, as apply placed them: where the row's string cell is in the file (and so
// in the game's copy of it), the cell's value for the game's own string, and its table (its start and the name's
// place and value, for the check that the game's copy is still that file). Per line: its row (index + 1, 0 = not
// placed) and its string's offset in the table's string table, the value the cell takes for it.
typedef struct { uint32_t cell, game, table, name_at, name; } Row;
static Row rows[NLINES];
static int nrows;
static uint8_t line_row[NLINES];
static uint32_t line_str[NLINES];

// The value a row's cell should have now: the last of its lines for the run as it is, else the game's own string.
static uint32_t wanted(int r) {
    uint32_t v = rows[r].game;
    for (int k = 0; k < NLINES; k++)
        if (line_row[k] == r + 1 && for_world(k)) v = line_str[k];
    return v;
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
    nrows = 0;
    if (n > UINT32_MAX) return NULL;   // cells and offsets are 32-bit
    memset(line_row, 0, sizeof line_row);
    if (n < 16 || memcmp(in, "BDAT", 4)) return NULL;
    uint32_t count = rd32(in + 8);
    if (16 + 4ull * count > n) return NULL;
    size_t extra = 0;
    for (int i = 0; i < NLINES; i++) extra += strlen(lines[i].text) + 1 + 4;   // every line: any can show later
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
                for (int k = 0; k < NLINES; k++) mine |= lines[k].table == name;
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
        int first = nrows;   // this table's rows start here
        for (int k = 0; scol >= 0 && keyed && coff + 4 <= rl && k < NLINES; k++) {   // the string cell inside a row
            if (placed[k] || lines[k].table != name) continue;
            for (uint32_t r = 0; r < rc && (size_t)ro + (r + 1ull) * rl <= so; r++) {   // rows lie before the strings
                if (rd32(t + ro + (size_t)r * rl) != lines[k].row) continue;
                uint32_t cell = (uint32_t)(o + ro + (size_t)r * rl + coff);
                int at = first;
                while (at < nrows && rows[at].cell != cell) at++;
                if (at == nrows)
                    rows[nrows++] = (Row){cell, rd32(t + ro + (size_t)r * rl + coff), (uint32_t)o, (uint32_t)(o + so + 1), name};
                size_t tl = strlen(lines[k].text) + 1;
                memcpy(nt + so + nsl, lines[k].text, tl);
                line_row[k] = (uint8_t)(at + 1), line_str[k] = nsl;
                nsl += (uint32_t)tl;
                placed[k] = 1;
                break;
            }
        }
        for (int r = first; r < nrows; r++) {   // each row's cell as this run starts
            uint32_t v = wanted(r);
            wr32(out + rows[r].cell, v);
            *done += v != rows[r].game;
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

// The game's copy of the file we served (its reads: sim_text_note_read), for sim_text_refresh. The game may read the
// header into a scratch buffer first, so a read that ends before the first table is no copy of ours; the copy's start
// is a read's address less its file offset, and it counts once the reads into it span every table (from the header's
// end to the file's end).
static char served[1300];   // the host path of the file we made
static size_t served_n, tables_at;   // its size; where its first table starts (the header's end)
static uint8_t *copy;   // the game's whole copy, once read (published with release; the poll reads it)
static uint8_t *reading;   // fs_host's thread only: the copy being read in, and the span read so far
static uint64_t read_lo, read_hi;
static int refresh_wanted, tried;

// Every row of the load's online prompt went into the file we served (a text mod's copy may lack one): else the box
// keeps the game's own rows.
int sim_text_prompt_ready(void) {
    if (!served[0]) return 0;
    for (int k = 0; k < NLINES; k++)
        if (lines[k].kind != ALL && !line_row[k]) return 0;
    return 1;
}
int sim_text_tried(void) { return __atomic_load_n(&tried, __ATOMIC_ACQUIRE); }
int sim_text_is_ours(const char *host) { return served[0] && host && !strcmp(host, served); }

// fs_host.c read_file, for a file sim_text_is_ours said is ours: a read of it into guest memory.
void sim_text_note_read(void *buf, int64_t off, uint64_t n) {
    if (off < 0 || !n || (uint64_t)off + n <= tables_at) return;   // the header alone: maybe a scratch buffer
    uint8_t *base = (uint8_t *)buf - off;
    if (reading != base) reading = base, read_lo = (uint64_t)off, read_hi = (uint64_t)off + n;
    if ((uint64_t)off < read_lo) read_lo = (uint64_t)off;
    if ((uint64_t)off + n > read_hi) read_hi = (uint64_t)off + n;
    if (read_lo <= tables_at && read_hi >= served_n) __atomic_store_n(&copy, base, __ATOMIC_RELEASE);
}

// Points each row's cell in the game's copy at the wording now wanted (on the controller-read thread, after the
// Online mode changed; each cell is one aligned 4-byte store). A row whose table no longer looks as we made it, or whose cell holds a value that is neither the game's
// nor one of ours, is left: its wording then follows at the next start.
static void refresh_now(void) {
    int set = 0, left = 0;
    for (int r = 0; r < nrows; r++) {
        uint8_t *cell = copy + rows[r].cell, *name = copy + rows[r].name_at, *table = copy + rows[r].table;
        int ok = plat_mem_readable((uint64_t)(uintptr_t)table, 4) && plat_mem_readable((uint64_t)(uintptr_t)name, 4) &&
                 plat_mem_readable((uint64_t)(uintptr_t)cell, 4) && !memcmp(table, "BDAT", 4) && rd32(name) == rows[r].name;
        uint32_t now = ok ? rd32(cell) : 0, want = wanted(r);
        int known = ok && now == rows[r].game;
        for (int k = 0; ok && !known && k < NLINES; k++) known = line_row[k] == r + 1 && now == line_str[k];
        if (!known) {
            left++;
            continue;
        }
        if (now != want) wr32(cell, want), set++;
    }
    rt_log("sim online: text: %d row(s) changed in the game's copy%s", set,
           left ? "; some rows left as they were (the copy isn't as made)" : "");
}

void sim_text_refresh(void) { __atomic_store_n(&refresh_wanted, 1, __ATOMIC_RELAXED); }

// Every controller read (sim_online_poll): a refresh asked for before the game had read the whole file waits for it.
void sim_text_poll(void) {
    if (!__atomic_load_n(&refresh_wanted, __ATOMIC_RELAXED) || !__atomic_load_n(&copy, __ATOMIC_ACQUIRE)) return;
    __atomic_store_n(&refresh_wanted, 0, __ATOMIC_RELAXED);
    refresh_now();
}

// A key is a text file of another language than ours: the game runs in that language, so our rows won't be in what it
// reads and the load's online prompt keeps the game's two choices.
// romfs_mods.c, for each file key the game asks for.
void sim_text_note_key(const char *key) {
    static int said;
    if (!key || __atomic_load_n(&said, __ATOMIC_RELAXED) || strncmp(key, "bdat/", 5)) return;
    const char *tail = strstr(key, "/common_ms.bdat");
    if (!tail || tail[15] || !strcmp(key, TEXT_KEY)) return;
    if (!__atomic_exchange_n(&said, 1, __ATOMIC_RELAXED)) sim_online_prompt_off("the game's language isn't English");
}

// key NULL: whether our text file is wanted at all this run. Every Online mode: the mode can change in the run.
int sim_text_wanted(const char *key) {
    return (!key || !strcmp(key, TEXT_KEY)) && sim_online_available();
}

// The RomFS mount the game's text file came from: sim_build.c reads the game's other files from the same one.
static char seen_mount[64];
const char *sim_text_mount(void) { return seen_mount[0] ? seen_mount : NULL; }

// The file with our lines, made from base (a host path: a text mod's copy or merge) or, without one, the game's own
// copy from its archive, written to <profile>/sim-online/ and its path copied to out. 0 when it can't be made: the
// caller serves what it would have served anyway.
static int serve(const char *key, const char *mount, const char *base, char *out, size_t cap);
int sim_text_serve(const char *key, const char *mount, const char *base, char *out, size_t cap) {
    if (mount) snprintf(seen_mount, sizeof seen_mount, "%s", mount);
    int ok = serve(key, mount, base, out, cap);
    __atomic_store_n(&tried, 1, __ATOMIC_RELEASE);   // made or not: sim_online_poll can now tell
    return ok;
}
static int serve(const char *key, const char *mount, const char *base, char *out, size_t cap) {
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
    size_t hdr = 16 + 4ull * rd32(patched + 8);   // apply checked the header and its table count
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
    snprintf(served, sizeof served, "%s", file), served_n = outn, tables_at = hdr;
    int want = 0, away = 0;
    for (int k = 0; k < NLINES; k++) want += for_world(k), away += sim_online_active() && lines[k].kind == ALL && !for_world(k);
    rt_log("sim online: text: %d rows ours in %s (from %s, %llu ms; %d lines for this mode); %d left as the game has them "
           "(cards another owner serves)", done, key, base ? "the mods' copy" : "the game's copy",
           (unsigned long long)(plat_now_ms() - t0), want, away);
    return 1;
}
