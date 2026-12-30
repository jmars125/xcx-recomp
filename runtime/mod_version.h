// The one order of mod versions, for the library's Update (mod_library.c).
#pragma once
#include <string.h>

#define VERSION_CAP 32   // bytes of a version, with its 0 (MODLIB_VERSION)

// Which of two versions is newer; tests/mod_library_keep_test.py has the table. A version is numbers with '.', '-' or
// '_' between them, with or without a 'v' in front, then nothing or a suffix. The numbers are compared as numbers
// (1.10 over 1.9), a missing one as 0 (1.0 is 1.0.0). With the same numbers the suffix decides: dev, alpha (or a<n>),
// beta (or b<n>), pre or preview, rc come before the release, in that order and each by its number; a single letter is
// a revision after it (1.2a over 1.2). "+..." says nothing. Between versions with the same numbers and any other
// suffix, or when one has no number in front (or is empty), neither is newer.

typedef struct { const char *at; size_t n; } Digits;
typedef struct { Digits part[VERSION_CAP]; int parts, rank; Digits number; int letter; } Version;   // rank -1: not one we can order
enum { VERSION_UNKNOWN = -1, VERSION_DEV, VERSION_ALPHA, VERSION_BETA, VERSION_PRE, VERSION_RC, VERSION_RELEASE, VERSION_REVISION };

static inline int digit(char c) { return c >= '0' && c <= '9'; }

static inline Digits digits(const char **p) {
    while (**p == '0') ++*p;
    Digits d = {*p, 0};
    while (digit(**p)) ++*p, d.n++;
    return d;
}

static inline int digits_cmp(Digits a, Digits b) {
    if (a.n != b.n) return a.n < b.n ? -1 : 1;
    return a.n ? memcmp(a.at, b.at, a.n) : 0;
}

// text in lower case into buf, which v points into; 0 when it doesn't start with a number.
static inline int version_read(const char *text, char buf[VERSION_CAP], Version *v) {
    memset(v, 0, sizeof *v);
    size_t n = 0;
    for (; *text && n < VERSION_CAP - 1; text++) buf[n++] = *text >= 'A' && *text <= 'Z' ? (char)(*text + 32) : *text;
    while (n && buf[n - 1] == ' ') n--;
    buf[n] = 0;
    const char *p = buf;
    while (*p == ' ') p++;
    p += *p == 'v';
    if (!digit(*p)) return 0;
    for (;;) {
        v->part[v->parts++] = digits(&p);
        if (!*p || !strchr("._-", *p) || !digit(p[1])) break;
        p++;
    }
    v->rank = VERSION_RELEASE;
    if (!*p || *p == '+') return 1;
    v->rank = VERSION_UNKNOWN;
    while (*p && strchr(" ._-", *p)) p++;
    const char *word = p;
    while (*p >= 'a' && *p <= 'z') p++;
    const size_t len = (size_t)(p - word);
    while (*p && strchr(" ._-", *p)) p++;
    const int numbered = digit(*p);
    v->number = digits(&p);
    if (!len || (*p && *p != '+')) return 1;
    static const struct { const char *word; int rank; } words[] = {
        {"dev", VERSION_DEV}, {"alpha", VERSION_ALPHA}, {"beta", VERSION_BETA}, {"pre", VERSION_PRE},
        {"preview", VERSION_PRE}, {"rc", VERSION_RC}};
    for (size_t i = 0; i < sizeof words / sizeof *words; i++)
        if (len == strlen(words[i].word) && !memcmp(word, words[i].word, len)) v->rank = words[i].rank;
    if (len == 1 && !numbered) v->rank = VERSION_REVISION, v->letter = *word;
    else if (len == 1 && *word <= 'b') v->rank = *word == 'a' ? VERSION_ALPHA : VERSION_BETA;
    return 1;
}

static inline int version_newer(const char *a, const char *b) {
    char x[VERSION_CAP], y[VERSION_CAP];
    Version v, w;
    if (!version_read(a, x, &v) || !version_read(b, y, &w)) return 0;
    for (int i = 0; i < v.parts || i < w.parts; i++) {
        const Digits none = {"", 0};
        const int c = digits_cmp(i < v.parts ? v.part[i] : none, i < w.parts ? w.part[i] : none);
        if (c) return c > 0;
    }
    if (v.rank < 0 || w.rank < 0) return 0;
    if (v.rank != w.rank) return v.rank > w.rank;
    if (v.letter != w.letter) return v.letter > w.letter;
    return digits_cmp(v.number, w.number) > 0;
}
