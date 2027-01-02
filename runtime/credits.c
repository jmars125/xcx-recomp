// Who built what: the credit lines of the settings rows, add-ons' credits for the values they serve, the credit line's
// text, and the Credits tab's people and projects (credits.h).
#include "credits.h"
#include "host.h"
#include "test_hooks.h"

#include <stdio.h>
#include <string.h>

// The credit lines, from the same row files cfg.c collects its tables from (tools/cfg_rows.py writes the list); the
// rows themselves are skipped here.
#define CFG_KEY(k)
#define CFG_INI(k, s)
#define CFG_ROW(k, s, d, v, l)
#define CFG_CREDIT(k, v, b, o) {k, v, b, o, NULL},
#define CFG_CREDIT_PARTS(k, v, p) {k, v, NULL, NULL, p},
static const Credit lines[] = {
#include "cfg_rows_list.h"
};
#undef CFG_KEY
#undef CFG_INI
#undef CFG_ROW
#undef CFG_CREDIT
#undef CFG_CREDIT_PARTS

// The Credits tab's people and projects, in one table: each entry's kind, then its fields. A person's topics, items and
// earlier work are the entries after theirs, up to the next person or project.
enum { COLLABORATOR, CONTRIBUTOR, PROJECT, TOPIC, ITEM, EARLIER };
#define CREDIT_COLLABORATOR(n) {COLLABORATOR, n, NULL, NULL},
#define CREDIT_CONTRIBUTOR(n) {CONTRIBUTOR, n, NULL, NULL},
#define CREDIT_CONTRIBUTOR_AS(n, s) {CONTRIBUTOR, s, n, NULL},
#define CREDIT_TOPIC(t) {TOPIC, t, NULL, NULL},
#define CREDIT_ITEM(v, t) {ITEM, t, v, NULL},
#define CREDIT_EARLIER(v, t, a) {EARLIER, t, v, a},
#define CREDIT_PROJECT(n, b, w) {PROJECT, n, b, w},
static const struct { int kind; const char *a, *b, *c; } entries[] = {
#include "credits.inc"
};
enum { ENTRIES = sizeof entries / sizeof *entries };
#undef CREDIT_COLLABORATOR
#undef CREDIT_CONTRIBUTOR
#undef CREDIT_CONTRIBUTOR_AS
#undef CREDIT_TOPIC
#undef CREDIT_ITEM
#undef CREDIT_EARLIER
#undef CREDIT_PROJECT

// Add-ons' credits (credit_set): written before the game starts, read by the menu later. The count is published after
// the entry is filled, so a reader never sees half an entry. One writer at a time: online_addon_register takes one
// add-on, and the test key below is for runs without one.
enum { SET_MAX = 8 };
static struct { Credit c; char by[CREDIT_BY_MAX]; } set[SET_MAX];
static int n_set;

static const char *bare(const char *key) { return key && !strncmp(key, "XCX_", 4) ? key + 4 : key; }

static int same(const char *a, const char *b) { return a && b && !strcmp(a, b); }

// a equals the n bytes at b (b need not end there).
static int same_n(const char *a, const char *b, size_t n) { return a && strlen(a) == n && !memcmp(a, b, n); }

// XCX_CREDIT_SET (test hooks): "KEY:value=name|name", a credit as an add-on gives it, for a test picture of a value an
// add-on credits (Online mode's Co-op) without the add-on. Read once, at the first lookup.
static void test_set(void) {
    static int done;
    if (done || !TEST_HOOKS_ON()) return;
    done = 1;
    const char *s = test_key("XCX_CREDIT_SET");
    if (!s) return;
    static char buf[256];   // the credit keeps pointers to its key and value
    char *colon = NULL, *eq = NULL;
    if (snprintf(buf, sizeof buf, "%s", s) < (int)sizeof buf && (colon = strchr(buf, ':')) && (eq = strchr(colon, '='))) {
        *colon = *eq = 0;
        credit_set(buf, colon + 1, eq + 1);
    } else {
        rt_log("credits: XCX_CREDIT_SET '%.80s' ignored: expected KEY:value=name|name, under 256 bytes", s);
    }
}

// The credit of the n bytes of value at v alone (no fallback to the row's): an add-on's, else its credit line.
static const Credit *value_credit(const char *key, const char *v, size_t n) {
    if (!key || !v || !n) return NULL;
    int k = __atomic_load_n(&n_set, __ATOMIC_ACQUIRE);
    for (int i = k - 1; i >= 0; i--)
        if (same(set[i].c.key, key) && same_n(set[i].c.value, v, n)) return &set[i].c;
    for (size_t i = 0; i < sizeof lines / sizeof *lines; i++)
        if (same(lines[i].key, key) && same_n(lines[i].value, v, n)) return &lines[i];
    return NULL;
}

const Credit *credit_find(const char *key, const char *value) {
    test_set();
    key = bare(key);
    const Credit *c = value ? value_credit(key, value, strlen(value)) : NULL;
    for (size_t i = 0; !c && key && i < sizeof lines / sizeof *lines; i++)
        if (same(lines[i].key, key) && !lines[i].value) c = &lines[i];
    return c;
}

// by as credit_set takes it: 1 to CREDIT_NAMES_MAX names, each under CREDIT_NAME_MAX bytes, all under CREDIT_BY_MAX
// (empty names between the "|" don't count; one name at least).
static int names_ok(const char *by) {
    int names = 0;
    if (strlen(by) >= CREDIT_BY_MAX) return 0;
    for (const char *p = by; *p;) {
        const char *e = strchr(p, '|');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l >= CREDIT_NAME_MAX || (l && ++names > CREDIT_NAMES_MAX)) return 0;
        p += l + (e != NULL);
    }
    return names > 0;
}

void credit_set(const char *key, const char *value, const char *by) {
    key = bare(key);
    if (!key || !value || !by) return;
    if (!names_ok(by) || n_set >= SET_MAX) {   // never silent, though no add-on comes near either today
        rt_log("credits: %s %s by '%.60s' not kept: %s", key, value, by,
               n_set >= SET_MAX ? "no room for another add-on credit"
                                : "1 to 16 names expected, each under 40 bytes, all under 128");
        return;
    }
    memcpy(set[n_set].by, by, strlen(by) + 1);
    set[n_set].c = (Credit){key, value, set[n_set].by, NULL, NULL};
    __atomic_store_n(&n_set, n_set + 1, __ATOMIC_RELEASE);
}

// Appends with snprintf's bounds: *n stays within cap, out stays terminated.
static void put(char *out, size_t cap, size_t *n, const char *fmt, const char *a, const char *b) {
    if (*n + 1 >= cap) return;
    int k = snprintf(out + *n, cap - *n, fmt, a, b);
    if (k > 0) *n += (size_t)k < cap - *n ? (size_t)k : cap - *n - 1;
}

// The name a credit line shows for the GitHub name in the n bytes at p: the one the person goes by, or NULL for the
// GitHub name itself.
static const char *shown_name(const char *p, size_t n) {
    for (int i = 0; i < ENTRIES; i++)
        if (entries[i].kind == CONTRIBUTOR && same_n(entries[i].b, p, n)) return entries[i].a;
    return NULL;
}

// by ("a|b|c") as "a, b and c" into names, each as shown_name has it: w->sep between names, w->last before the last;
// empty names are skipped.
static void names_join(const char *by, const CreditWords *w, char *names, size_t cap) {
    const char *seg[CREDIT_NAMES_MAX];
    size_t len[CREDIT_NAMES_MAX], k = 0;
    for (const char *p = by; *p && k < CREDIT_NAMES_MAX;) {   // credit_set and tools/credits.py keep it in bounds
        const char *e = strchr(p, '|');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l) seg[k] = p, len[k++] = l;
        p += l + (e != NULL);
    }
    size_t n = 0;
    names[0] = 0;
    for (size_t i = 0; i < k; i++) {
        char one[CREDIT_NAME_MAX];
        const char *as = shown_name(seg[i], len[i]);
        if (as) snprintf(one, sizeof one, "%s", as);
        else snprintf(one, sizeof one, "%.*s", (int)len[i], seg[i]);
        put(names, cap, &n, "%s%s", i == 0 ? "" : i == k - 1 ? w->last : w->sep, one);
    }
}

static const char *shown(const char *(*name)(const char *, void *), void *ctx, const char *value) {
    const char *s = name ? name(value, ctx) : NULL;
    return s ? s : value;
}

size_t credit_text(const char *key, const char *value, const char *(*name)(const char *value, void *ctx), void *ctx,
                   const CreditWords *w, char *out, size_t cap) {
    if (!out || !cap) return 0;
    out[0] = 0;
    key = bare(key);
    const Credit *c = credit_find(key, value);
    if (!c) return 0;
    char names[CREDIT_NAMES_MAX * (CREDIT_NAME_MAX + 8)], part[64];   // every name at its longest, with separators
    size_t n = 0;
    if (c->value && c->parts) {   // each part that has a credit, in the parts' order
        for (const char *p = c->parts; *p;) {
            const char *e = strchr(p, '|');
            size_t l = e ? (size_t)(e - p) : strlen(p);
            const Credit *pc = value_credit(key, p, l);
            p += l + (e != NULL);
            if (!pc || !pc->by) continue;
            names_join(pc->by, w, names, sizeof names);
            snprintf(part, sizeof part, "%s", pc->value);
            if (n) put(out, cap, &n, "%s%s", " · ", "");
            put(out, cap, &n, w->part, shown(name, ctx, part), names);
        }
        if (n) return n;
        c = credit_find(key, NULL);   // no part credited: the row's
        if (!c) return 0;
    }
    if (!c->by) return 0;
    names_join(c->by, w, names, sizeof names);
    if (c->value) put(out, cap, &n, w->part, shown(name, ctx, c->value), names);
    else put(out, cap, &n, w->added, names, "");
    if (c->based_on) put(out, cap, &n, w->based, c->based_on, "");
    return n;
}

// Where the i-th entry of a kind is, or -1 past the last.
static int entry_at(int kind, int i) {
    for (int k = 0; i >= 0 && k < ENTRIES; k++)
        if (entries[k].kind == kind && i-- == 0) return k;
    return -1;
}

static int person_at(int kind, int i, CreditPerson *out) {
    const int k = entry_at(kind, i);
    if (k < 0) return 0;
    *out = (CreditPerson){entries[k].a, entries[k].b, k};
    return 1;
}

int credit_collaborator(int i, CreditPerson *out) { return person_at(COLLABORATOR, i, out); }
int credit_contributor(int i, CreditPerson *out) { return person_at(CONTRIBUTOR, i, out); }

int credit_project(int i, const char **project, const char **by, const char **what) {
    const int k = entry_at(PROJECT, i);
    if (k < 0) return 0;
    *project = entries[k].a, *by = entries[k].b, *what = entries[k].c;
    return 1;
}

int credit_detail(const CreditPerson *p, int i, CreditDetail *out) {
    if (i < 0 || i >= ENTRIES - p->at - 1) return 0;
    for (int k = p->at + 1; k <= p->at + 1 + i; k++)
        if (entries[k].kind < TOPIC) return 0;   // the next person's or a project
    const int k = p->at + 1 + i, kind = entries[k].kind;
    *out = (CreditDetail){kind == TOPIC ? CREDIT_KIND_TOPIC : kind == ITEM ? CREDIT_KIND_ITEM : CREDIT_KIND_EARLIER,
                          entries[k].a, entries[k].b, entries[k].c};
    return 1;
}
