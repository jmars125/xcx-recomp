// What mods need of each other (runtime/mod_catalog_deps.h), for tests/mod_catalog_deps_test.py: version ranges,
// dependency states, health and reasons, on made rows. The reasons are the texts of runtime/ui_text.c (the .py writes
// them into mod_catalog_deps_texts.h). Prints "ok" and returns 0, or names the checks that failed and returns 1.
#include <string.h>

// Every id compared, to see how the work grows with the rows.
static unsigned long compared;
static int counted_strcmp(const char *a, const char *b) {
    compared++;
    return strcmp(a, b);
}
#include "../runtime/mod_catalog_version.c"
#define strcmp counted_strcmp
#include "../runtime/mod_catalog_deps.c"
#undef strcmp
#include "mod_catalog_deps_texts.h"

#include <stdio.h>

static int failed;
#define CHECK(c, what) do { if (!(c)) { printf("FAIL %s (line %d)\n", what, __LINE__); failed = 1; } } while (0)
#define WHY(id, text) CHECK(!strcmp(row(id)->health_why, text), row(id)->health_why)

// ---- made rows
static CatRow g_rows[CAT_MODS_MAX];
static int g_count;

static void clear(void) {
    memset(g_rows, 0, sizeof g_rows);
    g_count = 0;
}

static CatRow *add(const char *id, const char *version, int on) {
    CatRow *r = &g_rows[g_count++];
    snprintf(r->id, sizeof r->id, "%s", id);
    snprintf(r->name, sizeof r->name, "%s", id);
    snprintf(r->version, sizeof r->version, "%s", version);
    r->on = on;
    return r;
}

static void needs(CatRow *r, const char *id, const char *range) {
    CatDep *d = &r->needs[r->need_count++];
    snprintf(d->id, sizeof d->id, "%s", id);
    snprintf(d->range, sizeof d->range, "%s", range);
}

static void clashes(CatRow *r, const char *id, const char *range) {
    CatDep *d = &r->conflicts[r->conflict_count++];
    snprintf(d->id, sizeof d->id, "%s", id);
    snprintf(d->range, sizeof d->range, "%s", range);
}

static CatRow *row(const char *id) {
    for (int i = 0; i < g_count; i++)
        if (!strcmp(g_rows[i].id, id)) return &g_rows[i];
    printf("no row %s\n", id);
    exit(2);
}
static void apply(void) { cat_deps_apply(g_rows, g_count); }

static void versions(void) {
    static const struct { const char *version, *range; int want; } t[] = {
        {"1.2.0", "", 1}, {"junk", "", 1}, {"1.2.0", "   ", 1},
        {"1.2.0", "1.2.0", 1}, {"1.2.0", "1.2", 1}, {"1.2.1", "1.2.0", 0}, {"2.0.0", "2", 1}, {"2.1.0", "2", 0},
        {"1.2.0", ">=1.2", 1}, {"1.1.9", ">=1.2", 0}, {"2.0.0", ">=1.2", 1},
        {"1.2.0", ">1.2", 0}, {"1.2.1", ">1.2", 1},
        {"1.2.0", "<=1.2", 1}, {"1.2.1", "<=1.2", 0},
        {"1.9.9", "<2", 1}, {"2.0.0", "<2", 0},
        {"1.0.0", "1.x", 1}, {"1.99.3", "1.x", 1}, {"2.0.0", "1.x", 0}, {"0.9.0", "1.X", 0}, {"1.5.0", "1.*", 1},
        {"1.2.0", "1.2.x", 1}, {"1.2.7", "1.2.x", 1}, {"1.3.0", "1.2.x", 0},
        {"1.2.0", "^1.2", 1}, {"1.9.0", "^1.2", 1}, {"1.1.0", "^1.2", 0}, {"2.0.0", "^1.2", 0},
        {"0.3.0", "^0.3", 1}, {"0.3.9", "^0.3", 1}, {"0.4.0", "^0.3", 0}, {"0.2.9", "^0.3", 0},
        {"0.3.1", "^0.3.2", 0}, {"0.0.5", "^0", 1}, {"0.9.0", "^0", 1}, {"1.0.0", "^0", 0},
        {"1.5.0", ">=1.2, <2", 1}, {"2.0.0", ">=1.2, <2", 0}, {"1.1.0", ">=1.2,<2", 0}, {"1.5.0", " >= 1.2 , < 2 ", 1},
        {"10.0.0", ">=9", 1}, {"1.10.0", ">1.9", 1},
        {"1.2", ">=1.2.0", 1}, {"1", "1.0.0", 1},
        {"junk", ">=1.0", 0}, {"", "1.x", 0},
        // unreadable ranges, whatever the version
        {"1.0.0", "abc", -1}, {"1.0.0", ">=", -1}, {"1.0.0", "=1.0", -1}, {"1.0.0", "~1.0", -1},
        {"1.0.0", "1..2", -1}, {"1.0.0", "1.2.3.4", -1}, {"1.0.0", ">=1.x", -1}, {"1.0.0", "x", -1},
        {"1.0.0", "1.0,", -1}, {"1.0.0", ",1.0", -1}, {"1.0.0", "1.0 2.0", -1}, {"1.0.0", "1.x.0", -1},
        {"1.0.0", "-1.0", -1}, {"1.0.0", "1.0.0-beta", -1}, {"1.0.0", "9999999999", -1},
        {"1.0.0", ">=2, junk", -1}, {"junk", "junk", -1},
    };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
        const int got = cat_version_matches(t[i].version, t[i].range);
        if (got != t[i].want) {
            printf("FAIL version '%s' in '%s': %d, want %d\n", t[i].version, t[i].range, got, t[i].want);
            failed = 1;
        }
    }
    CHECK(cat_version_matches("1.0.0", NULL) == 1, "no range");
    unsigned v[3];
    CHECK(cat_version_parse(" 3.4 ", v) && v[0] == 3 && v[1] == 4 && v[2] == 0, "parse");
    CHECK(!cat_version_parse("3.4a", v) && !v[0] && !cat_version_parse(NULL, v), "parse rejects");
}

// Ranges in words (cat_range_words), in English.
static void range_words(void) {
    static const struct { const char *range, *want; } t[] = {
        {"", ""}, {"  ", ""}, {">=1.0", "1.0 or later"}, {">1", "newer than 1"}, {"<=2.1", "2.1 or earlier"},
        {"<2.0", "before 2.0"}, {"1.2.0", "1.2.0"}, {" 1.2 ", "1.2"}, {"1.x", "any 1.x"}, {"1.2.X", "any 1.2.X"},
        {"^1.2", "1.2 or later, before 2.0"}, {"^0.3", "0.3 or later, before 0.4"}, {"^0", "0 or later, before 1.0"},
        {"^2", "2 or later, before 3.0"}, {">=1.2, <2", "1.2 or later, before 2"}, {"<2,>=1.2", "1.2 or later, before 2"},
        {">=1, <=2", "1 to 2"}, {" >= 1.2 , < 2 ", "1.2 or later, before 2"},
        // no plain words: as written
        {">1, <2", ">1, <2"}, {">=1, <2, <3", ">=1, <2, <3"}, {"abc", "abc"}, {"1.0,", "1.0,"}, {"~1.0", "~1.0"},
        {">=", ">="}, {"=1.0", "=1.0"},
    };
    char out[96];
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
        cat_range_words(t[i].range, out, sizeof out);
        if (strcmp(out, t[i].want)) {
            printf("FAIL words '%s': '%s', want '%s'\n", t[i].range, out, t[i].want);
            failed = 1;
        }
    }
    cat_range_words(NULL, out, sizeof out);
    CHECK(!out[0], "words of NULL");
    cat_range_words(">=1.0", out, 4);
    CHECK(strlen(out) == 3, "words cut to cap");
}

static void chains(void) {
    clear();
    add("c", "1.0.0", 0);
    needs(add("b", "1.0.0", 0), "c", ">=1");
    needs(add("a", "1.0.0", 0), "b", "");
    apply();
    CHECK(row("a")->health == CAT_HEALTH_OK && row("b")->health == CAT_HEALTH_OK, "off mods with off needs are fine");
    CHECK(row("a")->needs[0].state == CAT_DEP_OFF && !strcmp(row("a")->needs[0].name, "b"), "need state off");

    row("a")->on = row("b")->on = row("c")->on = 1;
    apply();
    CHECK(row("a")->needs[0].state == CAT_DEP_MET && row("a")->health == CAT_HEALTH_OK, "met");

    row("c")->on = 0;
    apply();
    CHECK(row("b")->health == CAT_HEALTH_BLOCKED && row("a")->health == CAT_HEALTH_BLOCKED, "on with a need off");
    WHY("b", "Needs c: turned off");
    WHY("a", "Needs b, which can't run");

    row("c")->on = 1;
    apply();
    apply();
    CHECK(row("a")->health == CAT_HEALTH_OK && !row("a")->health_why[0], "clears again, and apply twice is the same");

    row("b")->on = 0;
    apply();
    WHY("a", "Needs b: turned off");
}

static void missing_and_wrong(void) {
    clear();
    add("core", "1.1.0", 1);
    needs(add("gone", "1.0.0", 0), "weather-core", ">=1.2");
    needs(add("any", "1.0.0", 0), "nothing", "");
    needs(add("old", "1.0.0", 1), "core", ">=1.2");
    needs(add("odd", "1.0.0", 0), "core", "latest");
    needs(add("top", "1.0.0", 0), "gone", "");
    apply();
    CHECK(row("gone")->health == CAT_HEALTH_BLOCKED, "missing blocks, on or off");
    CHECK(row("gone")->needs[0].state == CAT_DEP_MISSING, "missing state");
    WHY("gone", "Needs weather-core 1.2 or later: not installed");
    WHY("any", "Needs nothing: not installed");
    CHECK(row("old")->needs[0].state == CAT_DEP_WRONG_VERSION, "wrong version state");
    WHY("old", "Needs core 1.2 or later: has 1.1.0");
    CHECK(row("odd")->needs[0].state == CAT_DEP_WRONG_VERSION, "unreadable range is unmet");
    WHY("odd", "Needs core latest: unreadable version range");
    CHECK(row("top")->health == CAT_HEALTH_BLOCKED, "needing a stuck mod is stuck");
    WHY("top", "Needs gone, which can't run");

    clear();
    add("core", "", 1);
    add("beta", "1.2.0-beta", 1);
    needs(add("plain", "1.0.0", 0), "core", "");
    needs(add("ranged", "1.0.0", 0), "core", ">=1.2");
    needs(add("odd", "1.0.0", 0), "beta", ">=1.2");
    CatRow *lost = add("lost", "1.0.0", 0);
    needs(lost, "beta", "");
    lost->needs[0].range_bad = 1;
    apply();
    CHECK(row("plain")->health == CAT_HEALTH_OK, "any version will do, none too");
    WHY("ranged", "Needs core 1.2 or later: the installed one has no version");
    WHY("odd", "Needs beta 1.2 or later: has 1.2.0-beta");
    WHY("lost", "Needs beta: unreadable version range");
}

static void cycle(void) {
    clear();
    needs(add("a", "1.0.0", 0), "b", "");
    needs(add("b", "1.0.0", 0), "c", "");
    needs(add("c", "1.0.0", 0), "a", "");
    apply();
    row("a")->on = row("b")->on = row("c")->on = 1;
    apply();
    CHECK(row("a")->health == CAT_HEALTH_OK && row("c")->health == CAT_HEALTH_OK, "a whole cycle on is fine");
    row("c")->on = 0;
    apply();   // must end
    CHECK(row("a")->health == CAT_HEALTH_BLOCKED && row("b")->health == CAT_HEALTH_BLOCKED, "a broken cycle");
}

static void conflicts(void) {
    clear();
    add("old-weather", "1.5.0", 1);
    needs(add("on-top", "1.0.0", 1), "old-weather", "");
    clashes(add("new-weather", "1.0.0", 0), "old-weather", "<2");
    apply();
    CHECK(row("new-weather")->conflicts[0].state == CAT_DEP_CONFLICT_ON, "conflict on");
    CHECK(row("old-weather")->health == CAT_HEALTH_OK, "no note while one is off");
    row("new-weather")->on = 1;
    apply();
    CHECK(row("new-weather")->health == CAT_HEALTH_NOTE && row("old-weather")->health == CAT_HEALTH_NOTE,
          "a note on both");
    WHY("new-weather", "Conflicts with old-weather");
    WHY("old-weather", "Conflicts with new-weather");

    snprintf(row("old-weather")->version, CAT_VERSION, "2.0.0");
    apply();
    CHECK(row("new-weather")->health == CAT_HEALTH_OK && row("new-weather")->conflicts[0].state == CAT_DEP_MET,
          "out of the range: no conflict");

    // a version or a range that can't be read is a conflict
    static const char *const unreadable[] = {"1.4-beta", ""};
    for (int i = 0; i < 2; i++) {
        snprintf(row("old-weather")->version, CAT_VERSION, "%s", unreadable[i]);
        apply();
        CHECK(row("new-weather")->conflicts[0].state == CAT_DEP_CONFLICT_ON, "unreadable version: conflict state");
        WHY("new-weather", "Conflicts with old-weather");
        WHY("old-weather", "Conflicts with new-weather");
    }
    snprintf(row("old-weather")->version, CAT_VERSION, "2.0.0");
    row("new-weather")->conflicts[0].range_bad = 1;
    apply();
    WHY("new-weather", "Conflicts with old-weather");

    // of several, the first row's name is given, whichever side lists it
    clear();
    add("a", "1.0.0", 1);
    add("b", "1.0.0", 1);
    CatRow *c = add("c", "1.0.0", 1);
    clashes(c, "b", "");
    clashes(c, "a", "");
    apply();
    WHY("a", "Conflicts with c");
    WHY("b", "Conflicts with c");
    WHY("c", "Conflicts with a");
}

static void own_health(void) {
    clear();
    add("lib", "1.0.0", 1);
    CatRow *r = add("m", "1.0.0", 1);
    needs(r, "lib", "");
    r->health = CAT_HEALTH_NOTE;
    snprintf(r->health_why, sizeof r->health_why, "Overlaps 2 files");
    apply();
    WHY("m", "Overlaps 2 files");
    row("lib")->on = 0;
    apply();
    WHY("m", "Needs lib: turned off");
    row("lib")->on = 1;
    apply();
    CHECK(row("m")->health == CAT_HEALTH_NOTE, "the row's own note comes back");
    WHY("m", "Overlaps 2 files");

    // a mod blocked for its own reason can't run, nor can what needs it
    clear();
    r = add("broken", "1.0.0", 0);
    r->health = CAT_HEALTH_BLOCKED;
    snprintf(r->health_why, sizeof r->health_why, "Made for another game version");
    needs(add("user", "1.0.0", 0), "broken", "");
    apply();
    WHY("user", "Needs broken, which can't run");
}

static void full_and_long(void) {
    clear();
    add("last", "1.0.0", 0);
    for (int i = 1; i < CAT_MODS_MAX; i++) {
        char id[16], need[16];
        snprintf(id, sizeof id, "m%d", i);
        snprintf(need, sizeof need, "m%d", i - 1);
        needs(add(id, "1.0.0", 1), i > 1 ? need : "last", "");
    }
    apply();   // a chain through every row there can be
    CHECK(row("m511")->health == CAT_HEALTH_BLOCKED && row("m1")->needs[0].state == CAT_DEP_OFF, "the longest chain");
    WHY("m511", "Needs m510, which can't run");

    // the slowest set: every row on, with all its needs, each on the row after it, and nothing at the end; and as many
    // conflicts. An id is looked up once an entry, not once a round.
    clear();
    for (int i = 0; i < CAT_MODS_MAX; i++) {
        char id[16];
        snprintf(id, sizeof id, "m%d", i);
        CatRow *r = add(id, "1.0.0", 1);
        snprintf(id, sizeof id, "m%d", i + 1);
        for (int d = 0; d < CAT_NEEDS; d++) needs(r, id, ""), clashes(r, "none", "");
    }
    compared = 0;
    apply();
    WHY("m511", "Needs m512: not installed");
    WHY("m0", "Needs m1, which can't run");
    CHECK(compared < CAT_MODS_MAX * (2 * CAT_NEEDS + 2) * 12ul, "ids compared for the largest set");

    // the longest reason, in the longer of the two languages: whole
    other_language = 1;
    clear();
    CatRow *x = add("x", "999999999.999999999.9999-beta.1", 1);
    for (int i = 0; i < 96; i += 2) memcpy(x->name + i, "\xd0\x96", 2);
    needs(add("user", "1.0.0", 0), "x", ">=999999999.2,<=999999999.44444");
    apply();
    const char *why = row("user")->health_why;
    CHECK(strlen(why) > CAT_LINE && !strcmp(why + strlen(why) - strlen(x->version), x->version), "the longest reason is whole");
    other_language = 0;
}

int main(void) {
    versions();
    range_words();
    chains();
    missing_and_wrong();
    cycle();
    conflicts();
    own_health();
    full_and_long();
    if (!failed) printf("ok\n");
    return failed;
}
