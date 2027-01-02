// runtime/credits.c on made-up row files: the credit line's text for 1, 2 and 3 names, a value's own credit, a value
// credited as parts with 0, 1 and 2 parts credited, an add-on's credit over a value's line, a name shown for a
// GitHub one, the limits, and the Credits tab's lists. Built by tests/credits_test.py with a cfg_rows_list.h of its own
// (rows.inc beside it; the people and projects are runtime/credits.inc's). No game files.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "../runtime/credits.c"

// ---- stubs for what credits.c reaches
int g_test_hooks = 1;
static const char *test_value;
const char *test_key(const char *name) { return !strcmp(name, "XCX_CREDIT_SET") ? test_value : NULL; }
static char last_log[512];
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_log, sizeof last_log, fmt, ap);
    va_end(ap);
}

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const CreditWords words = {"Added by %s", "%s by %s", " · based on %s", " and ", ", "};

static const char *name_of(const char *value, void *ctx) {   // the menu's names of MODE's values
    (void)ctx;
    static const char *const names[][2] = {{"one", "One"}, {"two", "Two"}, {"both", "Both"}, {"off", "Off"}};
    for (size_t i = 0; i < sizeof names / sizeof *names; i++)
        if (!strcmp(names[i][0], value)) return names[i][1];
    return NULL;
}

static char out[320];
static const char *line(const char *key, const char *value) {
    size_t n = credit_text(key, value, name_of, NULL, &words, out, sizeof out);
    if (n != strlen(out)) printf("FAIL: credit_text returned %zu for '%s'\n", n, out), fails++;
    return out;
}
#define LINE(key, value, want) do { const char *got = line(key, value); \
    if (strcmp(got, want)) { printf("FAIL %s:%d: %s %s: '%s', want '%s'\n", __FILE__, __LINE__, key, \
                                    value ? value : "(row)", got, want); fails++; } } while (0)

int main(void) {
    test_value = "XCX_ONE:1=kim";   // the test key, read at the first lookup; its credit outlives the read
    LINE("ONE", "1", "1 by kim");
    LINE("ONE", "0", "Added by alice");

    // one, three names; the XCX_ prefix; a project
    LINE("XCX_ONE", NULL, "Added by alice");
    LINE("THREE", NULL, "Added by alice, bob and carol · based on Some Recomp");
    LINE("NONE", NULL, "");
    LINE("UNKNOWN", "x", "");
    // a value with its own line, a value without one (the row's)
    LINE("MODE", "one", "One by bob");
    LINE("MODE", "off", "Added by alice");
    LINE("MODE", "", "Added by alice");
    // parts: none credited (the row's), one credited
    LINE("MODE", "none", "Added by alice");
    LINE("MODE", "both", "One by bob");

    // an add-on's credit: two names, empty names skipped; then both parts credited
    credit_set("XCX_MODE", "two", "dave||erin|");
    LINE("MODE", "two", "Two by dave and erin");
    LINE("MODE", "both", "One by bob · Two by dave and erin");
    // an add-on's credit wins over the value's line, the newest first
    credit_set("MODE", "one", "frank");
    LINE("MODE", "one", "One by frank");

    // a small buffer: cut, terminated, the length returned
    char small[12];
    size_t n = credit_text("THREE", NULL, NULL, NULL, &words, small, sizeof small);
    CHECK(n == 11 && !strcmp(small, "Added by al"));
    CHECK(credit_text("THREE", NULL, NULL, NULL, &words, small, 0) == 0);

    // limits: names too long, then no room: logged, not kept
    char lng[CREDIT_BY_MAX + 1];
    memset(lng, 'x', CREDIT_BY_MAX);
    lng[CREDIT_BY_MAX] = 0;
    credit_set("MODE", "off", lng);
    CHECK(strstr(last_log, "not kept"));
    LINE("MODE", "off", "Added by alice");
    last_log[0] = 0;   // no name at all; a name of 40 bytes; 17 names
    credit_set("MODE", "off", "|");
    CHECK(strstr(last_log, "not kept"));
    last_log[0] = 0;
    credit_set("MODE", "off", "1234567890123456789012345678901234567890");
    CHECK(strstr(last_log, "not kept"));
    last_log[0] = 0;
    credit_set("MODE", "off", "a|b|c|d|e|f|g|h|i|j|k|l|m|n|o|p|q");
    CHECK(strstr(last_log, "not kept"));
    LINE("MODE", "off", "Added by alice");
    credit_set("MODE", "off", "a|b|c|d|e|f|g|h|i|j|k|l|m|n|o|p");   // 16: kept, all of them
    LINE("MODE", "off", "Off by a, b, c, d, e, f, g, h, i, j, k, l, m, n, o and p");
    for (int i = n_set; i < SET_MAX; i++) credit_set("ONE", "1", "gina");
    credit_set("ONE", "1", "hal");
    CHECK(strstr(last_log, "no room"));
    // the caller's string is copied: changing it later changes nothing
    char by[16] = "ivy";
    n_set = 0;
    credit_set("MODE", "two", by);
    strcpy(by, "zed");
    LINE("MODE", "two", "Two by ivy");

    // a contributor who goes by another name: that one in a credit line, for the whole GitHub name only
    credit_set("MODE", "one", "m90403|WarpedEdge");
    LINE("MODE", "one", "One by Fainted93 and WarpedEdge");
    credit_set("MODE", "one", "m9040|m904033");
    LINE("MODE", "one", "One by m9040 and m904033");

    // the Credits tab's lists (runtime/credits.inc itself, which credits.c includes from its own folder): in order, every
    // entry once, 0 past the end and before the start
    CreditPerson p;
    CreditDetail d;
    CHECK(credit_collaborator(0, &p) && !strcmp(p.name, "jmars125") && !p.github);
    CHECK(credit_collaborator(1, &p) && !strcmp(p.name, "TechnoOerba"));
    int seen = 0, both = 0, projects = 0;
    for (int kind = 0; kind < 2; kind++)
        for (int i = 0; kind ? credit_contributor(i, &p) : credit_collaborator(i, &p); i++) {
            int n = 0, earlier = 0;
            for (; credit_detail(&p, n, &d); n++) {
                if (!n) CHECK(d.kind == CREDIT_KIND_TOPIC);
                CHECK(d.text && !d.version == (d.kind == CREDIT_KIND_TOPIC) && !d.after == (d.kind != CREDIT_KIND_EARLIER));
                CHECK(!earlier || d.kind == CREDIT_KIND_EARLIER);   // it goes last
                earlier |= d.kind == CREDIT_KIND_EARLIER;
            }
            CHECK(n >= 2 && !credit_detail(&p, -1, &d) && !credit_detail(&p, n + 1, &d) && !credit_detail(&p, 1 << 30, &d));
            seen += 1 + n;
            both += p.github && !strcmp(p.name, "Fainted93") && !strcmp(p.github, "m90403");
        }
    CHECK(both == 1);
    const char *a, *b, *c;
    while (credit_project(projects, &a, &b, &c)) projects++;
    CHECK(projects >= 3 && seen + projects == ENTRIES);
    CHECK(!credit_contributor(-1, &p) && credit_project(0, &a, &b, &c) && !strcmp(a, "TotK Recomp") && *b && *c);

    if (fails) return 1;
    puts("ok: credits.c lines, parts, add-on credits and limits");
    return 0;
}
