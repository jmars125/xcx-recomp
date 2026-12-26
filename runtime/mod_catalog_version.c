// Version numbers and ranges of mod.json "depends" / "conflicts" (mod_catalog_deps.h).
#include "mod_catalog_deps.h"
#include "ui_text.h"

#include <stdio.h>
#include <string.h>

static const char *skip_space(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

// Up to three dot-separated numbers at *p; with wild, a last part may be 'x', 'X' or '*'. Returns the number of
// numeric parts (0: nothing readable) and moves *p past what was read; *wild_at is set to 1 when it ended in a
// wildcard.
static int parts(const char **p, unsigned v[3], int wild, int *wild_at) {
    const char *s = *p;
    int n = 0;
    v[0] = v[1] = v[2] = 0;
    *wild_at = 0;
    for (;;) {
        if (wild && n && (*s == 'x' || *s == 'X' || *s == '*')) { *wild_at = 1; s++; break; }
        if (*s < '0' || *s > '9') return 0;
        unsigned value = 0;
        int digits = 0;
        while (*s >= '0' && *s <= '9') {
            if (++digits > 9) return 0;
            value = value * 10 + (unsigned)(*s++ - '0');
        }
        v[n++] = value;
        if (*s != '.' || n == 3) break;
        s++;
    }
    *p = s;
    return n;
}

int cat_version_parse(const char *s, unsigned v[3]) {
    int wild;
    v[0] = v[1] = v[2] = 0;
    if (!s) return 0;
    const char *p = skip_space(s);
    if (parts(&p, v, 0, &wild) && !*skip_space(p)) return 1;
    v[0] = v[1] = v[2] = 0;
    return 0;
}

static int compare(const unsigned a[3], const unsigned b[3]) {
    for (int i = 0; i < 3; i++)
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

enum { OP_EXACT, OP_GE, OP_GT, OP_LE, OP_LT, OP_CARET };

typedef struct { int op, wild; char text[CAT_VERSION]; unsigned v[3]; int n; } Cond;

// One condition at *p ("<2", "^1.2", "1.x"): 1 when it reads, moving *p past it and its ','.
static int read_cond(const char **p, Cond *c) {
    const char *s = skip_space(*p);
    c->op = OP_EXACT;
    if (s[0] == '>' && s[1] == '=') c->op = OP_GE, s += 2;
    else if (s[0] == '<' && s[1] == '=') c->op = OP_LE, s += 2;
    else if (s[0] == '>') c->op = OP_GT, s++;
    else if (s[0] == '<') c->op = OP_LT, s++;
    else if (s[0] == '^') c->op = OP_CARET, s++;
    s = skip_space(s);
    const char *start = s;
    c->n = parts(&s, c->v, c->op == OP_EXACT, &c->wild);
    if (!c->n || (size_t)(s - start) >= sizeof c->text) return 0;
    snprintf(c->text, sizeof c->text, "%.*s", (int)(s - start), start);
    s = skip_space(s);
    if ((*s && *s != ',') || (*s == ',' && !*skip_space(s + 1))) return 0;
    *p = *s ? s + 1 : s;
    return 1;
}

int cat_version_matches(const char *version, const char *range) {
    if (!range || !*skip_space(range)) return 1;
    unsigned have[3];
    int all = cat_version_parse(version, have);
    // Every condition is read even after one fails, so a bad range is reported whatever the version is.
    for (const char *p = range; *p;) {
        Cond w;
        if (!read_cond(&p, &w)) return -1;
        const int c = compare(have, w.v);
        if (w.wild) all = all && have[0] == w.v[0] && (w.n < 2 || have[1] == w.v[1]);
        else if (w.op == OP_GE) all = all && c >= 0;
        else if (w.op == OP_GT) all = all && c > 0;
        else if (w.op == OP_LE) all = all && c <= 0;
        else if (w.op == OP_LT) all = all && c < 0;
        // as in semver, below 1.0 the minor version is the one that breaks: ^0.3 stays within 0.3
        else if (w.op == OP_CARET) all = all && c >= 0 && have[0] == w.v[0] && (w.v[0] || w.n < 2 || have[1] == w.v[1]);
        else all = all && c == 0;
    }
    return all;
}

// ---- a range in words, for the player (UI_CAT_VERSION_*: "1.0 or later", "before 2.0", "1.2 or later, before 2.0")

void cat_range_words(const char *range, char *out, size_t cap) {
    if (!cap) return;
    out[0] = 0;
    if (!range || !*skip_space(range)) return;
    Cond c[2];
    int n = 0;
    const char *p = range;
    while (*skip_space(p)) {
        if (n == 2 || !read_cond(&p, &c[n])) {   // more than two conditions, or unreadable: as written
            snprintf(out, cap, "%s", skip_space(range));
            return;
        }
        n++;
    }
    if (n == 1 && c[0].op == OP_CARET) {   // ^1.2: 1.2 or later, before 2.0; below 1.0 the minor is the one that breaks
        char upper[CAT_VERSION];
        if (c[0].v[0] || c[0].n < 2) snprintf(upper, sizeof upper, "%u.0", c[0].v[0] + 1);
        else snprintf(upper, sizeof upper, "0.%u", c[0].v[1] + 1);
        snprintf(out, cap, menu_text(UI_CAT_VERSION_FROM_BEFORE), c[0].text, upper);
        return;
    }
    if (n == 1) {
        if (c[0].wild) snprintf(out, cap, menu_text(UI_CAT_VERSION_SERIES), skip_space(range));
        else if (c[0].op == OP_EXACT) snprintf(out, cap, "%s", c[0].text);
        else {
            const UiTextId id = c[0].op == OP_GE ? UI_CAT_VERSION_GE : c[0].op == OP_GT ? UI_CAT_VERSION_GT
                              : c[0].op == OP_LE ? UI_CAT_VERSION_LE : UI_CAT_VERSION_LT;
            snprintf(out, cap, menu_text(id), c[0].text);
        }
        return;
    }
    const Cond *lo = c[0].op == OP_GE ? &c[0] : c[1].op == OP_GE ? &c[1] : NULL;
    const Cond *hi = lo == &c[0] ? &c[1] : &c[0];
    if (lo && hi->op == OP_LT) snprintf(out, cap, menu_text(UI_CAT_VERSION_FROM_BEFORE), lo->text, hi->text);
    else if (lo && hi->op == OP_LE) snprintf(out, cap, menu_text(UI_CAT_VERSION_FROM_TO), lo->text, hi->text);
    else snprintf(out, cap, "%s", skip_space(range));   // a pair with no plain words (">1, <2"): as written
}
