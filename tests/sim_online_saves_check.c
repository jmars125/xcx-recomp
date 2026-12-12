// Host check of what simulated online writes to disk (docs/sim-online/saves.md): runtime/sim_text.c, the one part that
// writes a file, is driven with a stand-in text file and a profile folder, and every file call it makes is recorded.
// With Online mode on it writes one file per language, <profile>/sim-online/<folder>/common_ms.bdat, and nothing under
// the profile's save data; with Online mode Off it isn't asked for the text at all. Run by tests/sim_online_saves_test.py. No game files.
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/sim_text.c"

#define TEXT_KEY "bdat/us/common_ms.bdat"

// ---- stubs for what sim_text.c reaches
static int active, owners[OPT_COUNT];
int sim_online_active(void) { return active; }
int online_owner(int opt) { return opt >= 0 && opt < OPT_COUNT ? owners[opt] : OWN_GAME; }
int sim_owns(int opt) { return online_owner(opt) == OWN_SIM; }

static RtConfig config = {.profile = "PROFILE"};
const RtConfig *rt_config(void) { return &config; }

void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

// Every path a file call names, in order: "read <path>", "mkdir <path>", "write <path>".
static char calls[16][1400];
static int ncalls;
static void note(const char *what, const char *path) {
    if (ncalls < 16) snprintf(calls[ncalls++], sizeof calls[0], "%s %s", what, path);
}
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    note("read", path);
    *size = 0;
    return NULL;
}
uint64_t plat_now_ns(void) { return 0; }
void plat_file_mkdir_p(const char *path) { note("mkdir", path); }
static size_t written;
int plat_file_write_atomic(const char *path, const void *data, size_t n) {
    (void)data;
    note("write", path);
    written = n;
    return 1;
}

// The game's text file as the archive gives it: a BDAT file with no tables (enough for sim_text.c to copy it).
uint8_t *bdat_game_copy(const char *mount, const char *key, size_t *n, char *why, size_t cap) {
    (void)mount, (void)key, (void)why, (void)cap;
    uint8_t *d = calloc(1, 16);
    if (d) memcpy(d, "BDAT", 4), *n = 16;
    return d;
}

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

// ---- made-up BDAT files for apply() (no game data): a table of rc rows, each an id (type 9) and a string (type 7)
enum { THDR = 48, TCOLS = 8, TSL = 8 };
static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static uint32_t at(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static size_t table(uint8_t *t, uint32_t name, const uint32_t *ids, uint32_t rc, uint32_t co) {
    uint32_t ro = THDR + TCOLS, so = ro + 8 * rc;
    memset(t, 0, so + TSL);
    memcpy(t, "BDAT", 4);
    put32(t + 4, 0x3004), put32(t + 8, 2), put32(t + 12, rc), put32(t + 24, co), put32(t + 32, ro), put32(t + 36, 8);
    put32(t + 40, so), put32(t + 44, TSL);
    t[THDR] = 9, t[THDR + 3] = 7;
    for (uint32_t r = 0; r < rc; r++) put32(t + ro + 8 * r, ids[r]);   // string cells 0: the empty string at the start
    put32(t + so + 1, name);
    return so + TSL;
}
static size_t file(uint8_t *f, const uint8_t *const *tabs, const size_t *lens, uint32_t count) {
    size_t o = 16 + 4 * count;
    memcpy(f, "BDAT", 4);
    put32(f + 8, count);
    for (uint32_t i = 0; i < count; i++) {
        put32(f + 16 + 4 * i, (uint32_t)o);
        memcpy(f + o, tabs[i], lens[i]);
        o += lens[i];
    }
    put32(f + 12, (uint32_t)o);
    return o;
}

static const uint8_t *const *one_of(const uint8_t *t, size_t len) {
    static const uint8_t *one[1];
    (void)len;
    one[0] = t;
    return one;
}

// Each line's texts in language lang, as sim_text_serve picks them.
static const char *const *texts_in(int lang) {
    static const char *texts[NLINES];
    int missing;
    pick(lang, texts, &missing);
    return texts;
}

static void check_apply(void) {
    static uint8_t a[512], b[512], f[4096];
    const uint32_t tips[] = {lines[0].row, 0x12345678u, lines[1].row, lines[2].row};   // one row that isn't ours
    const uint32_t other[] = {lines[0].row};
    size_t la = table(a, TIPS, tips, 4, THDR), lb = table(b, 0x11111111u, other, 1, THDR);
    size_t outn, n;
    int done;

    // Our three tips go in, each cell points at its string, the row that isn't ours keeps its cell, and the table after
    // (another name, with one of our row ids in it) moves along unchanged.
    const uint8_t *two[] = {a, b};
    const size_t two_len[] = {la, lb};
    n = file(f, two, two_len, 2);
    uint8_t *o = apply(f, n, texts_in(US), &outn, &done);
    CHECK(o && done == 3);
    if (o) {
        const uint8_t *t = o + at(o + 16);
        uint32_t so = at(t + 40), ro = at(t + 32);
        CHECK(!strcmp((const char *)t + so + at(t + ro + 4), lines[0].text[US]));
        CHECK(at(t + ro + 12) == 0);
        CHECK(!strcmp((const char *)t + so + at(t + ro + 20), lines[1].text[US]));
        size_t tlen = (so + at(t + 44) + 3) & ~(size_t)3;
        CHECK(at(o + 20) == at(o + 16) + tlen);
        CHECK(!memcmp(o + at(o + 20), b, lb));
        CHECK(at(o + 12) == outn);
        free(o);
    }

    // A line with no text in the language: its cell keeps the game's own line, the others go in.
    {
        const char *texts[NLINES];
        memcpy(texts, texts_in(JP), sizeof texts);
        texts[1] = NULL;
        n = file(f, two, two_len, 2);
        o = apply(f, n, texts, &outn, &done);
        CHECK(o && done == 2);
        if (o) {
            const uint8_t *t = o + at(o + 16);
            uint32_t so = at(t + 40), ro = at(t + 32);
            CHECK(!strcmp((const char *)t + so + at(t + ro + 4), lines[0].text[JP]));
            CHECK(at(t + ro + 20) == 0);   // the game's cell, untouched
            CHECK(!strcmp((const char *)t + so + at(t + ro + 28), lines[2].text[JP]));
            free(o);
        }
    }

    // A file that repeats our table: each line still goes in once, inside the buffer apply() sized.
    const uint8_t *four[] = {a, a, a, a};
    const size_t four_len[] = {la, la, la, la};
    n = file(f, four, four_len, 4);
    o = apply(f, n, texts_in(US), &outn, &done);
    CHECK(o && done == 3);
    free(o);

    // A table that starts inside the file's header: refused, nothing written past the buffer.
    n = file(f, one_of(a, la), &la, 1);
    put32(f + 16, 0);
    o = apply(f, n, texts_in(US), &outn, &done);
    CHECK(!o);
    free(o);

    // Column offsets past the table (wrapping in 32 bits, or just past its end): nothing read there, nothing placed.
    const uint32_t cos[] = {0xFFFFFFFDu, 0xFFFFFFFFu, 4000u};
    for (int i = 0; i < 3; i++) {
        size_t lh = table(a, TIPS, tips, 4, cos[i]);
        const uint8_t *one[] = {a};
        n = file(f, one, &lh, 1);
        o = apply(f, n, texts_in(US), &outn, &done);
        CHECK(done == 0);
        free(o);
    }
}

int main(void) {
    char out[1400];

    // Online mode Off: the text isn't wanted, so the game's own file is served and nothing is written.
    active = 0;
    CHECK(!sim_text_wanted(TEXT_KEY) && !sim_text_wanted(NULL));
    CHECK(sim_text_language("bdat/jp/common_ms.bdat") < 0);

    // Online mode on (Simulated): one file, in <profile>/sim-online/us/, made from the game's copy.
    active = 1;
    for (int o = 0; o < OPT_COUNT; o++) owners[o] = OWN_SIM;
    CHECK(sim_text_wanted(TEXT_KEY));
    CHECK(!sim_text_wanted("bdat/us/other.bdat"));
    ncalls = 0;
    CHECK(sim_text_serve(TEXT_KEY, "romfs", NULL, out, sizeof out) == 1);
    CHECK(!strcmp(out, "PROFILE/sim-online/us/common_ms.bdat"));
    int writes = 0;
    for (int i = 0; i < ncalls; i++) {
        printf("  %s\n", calls[i]);
        const char *path = strchr(calls[i], ' ') + 1;
        CHECK(!strncmp(path, "PROFILE/sim-online", 18));   // only simulated online's own folder
        CHECK(!strstr(path, "save"));                       // nothing under the game's save data
        writes += !strncmp(calls[i], "write ", 6);
    }
    CHECK(writes == 1 && written >= 16);

    check_apply();

    // Every language's file is ours, each made from that language's copy and written to its own folder; a folder the
    // game doesn't ship, and any other file, is not.
    CHECK(sim_text_wanted(NULL));
    CHECK(sim_text_language("bdat/jp/common_ms.bdat") == JP && sim_text_language("bdat/tw/common_ms.bdat") == TW);
    CHECK(sim_text_language("bdat/nl/common_ms.bdat") < 0 && sim_text_language("bdat/jp/common.bdat") < 0);
    CHECK(sim_text_language("bdat/usx/common_ms.bdat") < 0 && sim_text_language("bdat/us/common_ms.bdatx") < 0);
    CHECK(!sim_text_wanted("bdat/common_ms.bdat"));
    ncalls = 0;
    CHECK(sim_text_serve("bdat/jp/common_ms.bdat", "romfs", NULL, out, sizeof out) == 1);
    CHECK(!strcmp(out, "PROFILE/sim-online/jp/common_ms.bdat"));
    CHECK(sim_text_serve("bdat/nl/common_ms.bdat", "romfs", NULL, out, sizeof out) == 0);

    // Every line has a text in all nine languages (a missing one shows the game's own line, never English), each with
    // the English line's highlight tags.
    for (int k = 0; k < NLINES; k++) {
        for (int l = 0; l < NLANGS; l++) {
            const char *t = lines[k].text[l];
            if (!t) {
                printf("FAIL line %d (row %u) has no %s text\n", k, lines[k].row, folders[l]);
                fails++;
                continue;
            }
            int tags = 0, en = 0;
            for (const char *p = t; (p = strstr(p, "[ST:")); p++) tags++;
            for (const char *p = lines[k].text[US]; (p = strstr(p, "[ST:")); p++) en++;
            if (tags != en) {
                printf("FAIL line %d (row %u) %s: %d tags, English has %d\n", k, lines[k].row, folders[l], tags, en);
                fails++;
            }
        }
    }
    // A row with a hybrid line: exactly one of its two lines goes in, the usual one while simulated online serves every
    // way into a squad, the hybrid one once a co-op add-on serves one (Hybrid: Play with Friends is the add-on's), and the
    // squad screen's "simulated, nothing uploaded" message keeps the game's words then.
    int nhybrid = 0;
    for (int k = 0; k < NLINES; k++) nhybrid += lines[k].hybrid;
    CHECK(nhybrid >= 2);
    const int ways_in[] = {OPT_FRIENDS, OPT_CREATE, OPT_PASSCODE, -1};   // -1: none is the add-on's
    for (int w = 0; w < 4; w++) {
        int ext = ways_in[w] >= 0;
        if (ext) owners[ways_in[w]] = OWN_EXT;
        const char *texts[NLINES];
        int missing;
        int want = pick(KR, texts, &missing);
        CHECK(missing == 0);
        CHECK(want == NLINES - nhybrid - ext);   // one line per row; with the add-on, the message goes too
        for (int k = 0; k < NLINES; k++) {
            int same = 0, on = 0;
            for (int j = 0; j < NLINES; j++)
                if (lines[j].table == lines[k].table && lines[j].row == lines[k].row) same++, on += texts[j] != NULL;
            if (lines[k].hybrid || same > 1) CHECK(on == 1 && (texts[k] != NULL) == (lines[k].hybrid == ext));
            if (lines[k].row == 545504484u) CHECK((texts[k] != NULL) == !ext);
        }
        CHECK(rows_left() == ext);   // with the add-on only the message is left; the two tutorial rows change
        if (ext) owners[ways_in[w]] = OWN_SIM;
    }
    // Quick Assignment itself not simulated online's (only test keys do that): the hybrid line, which says its squad is
    // simulated, isn't written either, and the row keeps the game's words.
    owners[OPT_QUICK] = OWN_EXT;
    {
        const char *texts[NLINES];
        int missing;
        pick(KR, texts, &missing);
        for (int k = 0; k < NLINES; k++)
            if (lines[k].row == 1947596136u || lines[k].row == 2198958457u) CHECK(!texts[k]);
    }
    owners[OPT_QUICK] = OWN_SIM;

    // A text mod's copy as the base: read from where the mod manager put it, written to the same one place.
    ncalls = 0;
    CHECK(sim_text_serve(TEXT_KEY, "romfs", "MODS/common_ms.bdat", out, sizeof out) == 0);   // unreadable: not served
    CHECK(ncalls == 1 && !strcmp(calls[0], "read MODS/common_ms.bdat"));

    if (fails) return 1;
    printf("ok: simulated online writes only <profile>/sim-online/<language>/common_ms.bdat, and nothing with Online "
           "mode Off\n");
    return 0;
}
