// Mods the library withdrew: the records of index-4.json's "withdrawn" (mod_library.c reads them), how they are
// remembered in mod-withdrawn.txt beside the exe, and which installed mod a record is about. Nothing here removes or
// switches off a mod.
//
// The file has a line per record, "mod <id> <part or -> <reason> <date> <all or some>", then its "version <version>"
// lines (some: only those are withdrawn) and "note <language> <text>" lines. Those three kinds of line and the first
// line are this code's; any other line with text, a "#" comment too, stays when the records are written again.
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_id_rule.h"

#define MOD_WITHDRAWN_MOST 256     // records; the library's builder takes no more
#define MOD_WITHDRAWN_TEXT 4096   // a record's versions, and its notes: the builder's limit for a whole record
#define MOD_WITHDRAWN_HEAD "# Mods taken out of the mod library. XCX Recomp writes this file.\n"

typedef struct {
    char id[65], part[33];       // part: empty in the record of a whole entry
    char reason[16], date[11];   // reason: a word of the library's ("broken", "saves", ...); a later one is kept too
    int some;                    // only the versions listed are withdrawn
    int skipped, over;           // versions that could not be read; more versions than MOD_WITHDRAWN_TEXT holds
    char *versions;              // each with a '\n' after it (heap)
    char *notes;                 // "<language> <text>\n" each (heap)
} ModWithdrawn;

typedef struct {
    int n;
    ModWithdrawn *r;             // heap, MOD_WITHDRAWN_MOST once one is added
    int left;                    // records and versions that were left out, for the log
} ModWithdrawals;

static inline void mod_withdrawn_free(ModWithdrawals *w) {
    for (int i = 0; i < w->n; i++) free(w->r[i].versions), free(w->r[i].notes);
    free(w->r);
    w->r = NULL, w->n = w->left = 0;
}

// s holds only bytes of set, and at least one.
static inline int mod_withdrawn_word(const char *s, const char *set) { return *s && s[strspn(s, set)] == 0; }

// A part's id: a lower-case letter, then letters, digits and "-", 32 at most.
static inline int mod_withdrawn_part(const char *s) {
    return *s >= 'a' && *s <= 'z' && strlen(s) <= 32 && mod_withdrawn_word(s, "abcdefghijklmnopqrstuvwxyz0123456789-");
}

static inline int mod_withdrawn_date(const char *s) {
    if (strlen(s) != 10) return 0;
    for (int i = 0; i < 10; i++)
        if (i == 4 || i == 7 ? s[i] != '-' : s[i] < '0' || s[i] > '9') return 0;
    return 1;
}

static inline int mod_withdrawn_one_line(const char *s) {
    for (; *s; s++)
        if ((unsigned char)*s < 0x20) return 0;
    return 1;
}

static inline void mod_withdrawn_append(char **to, const char *a, const char *b) {
    const size_t had = *to ? strlen(*to) : 0, more = strlen(a) + strlen(b) + 2;
    char *s = (char *)realloc(*to, had + more);
    if (!s) return;
    snprintf(s + had, more, "%s%s\n", a, b);
    *to = s;
}

static inline void mod_withdrawn_version(ModWithdrawn *r, const char *version) {
    const size_t n = strlen(version);
    if (!n || n >= 32 || !mod_withdrawn_one_line(version)) r->skipped++;
    else if ((r->versions ? strlen(r->versions) : 0) + n + 1 > MOD_WITHDRAWN_TEXT) r->over = 1;
    else mod_withdrawn_append(&r->versions, version, "");
}

static inline void mod_withdrawn_note(ModWithdrawn *r, const char *language, const char *text) {
    char head[18];
    if (strlen(language) > 15 || !mod_withdrawn_word(language, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-")) return;
    if (!*text || !mod_withdrawn_one_line(text)) return;
    snprintf(head, sizeof head, "%s ", language);
    // one that doesn't fit is left out: the mod is withdrawn with or without it
    if ((r->notes ? strlen(r->notes) : 0) + strlen(head) + strlen(text) + 1 <= MOD_WITHDRAWN_TEXT)
        mod_withdrawn_append(&r->notes, head, text);
}

// Takes r, its heap with it: added when it says which mod, why and when, else left out and counted, as are those past
// the most. So is one of some versions with none to name.
static inline void mod_withdrawn_add(ModWithdrawals *w, ModWithdrawn *r) {
    const int ok = mod_id_valid(r->id, strlen(r->id)) && (!r->part[0] || mod_withdrawn_part(r->part)) &&
                   r->reason[0] >= 'a' && r->reason[0] <= 'z' &&
                   mod_withdrawn_word(r->reason, "abcdefghijklmnopqrstuvwxyz0123456789-") && mod_withdrawn_date(r->date) &&
                   !r->over && (!r->some || r->versions) && w->n < MOD_WITHDRAWN_MOST;
    if (ok && !w->r) w->r = (ModWithdrawn *)calloc(MOD_WITHDRAWN_MOST, sizeof *w->r);
    w->left += r->skipped;
    if (ok && w->r) w->r[w->n++] = *r;
    else free(r->versions), free(r->notes), w->left++;
    r->versions = r->notes = NULL;
}

// The records of the file's text, which this cuts into lines.
static inline void mod_withdrawn_read(char *text, ModWithdrawals *w) {
    ModWithdrawn r = {0};
    int open = 0;
    for (char *line = text, *next; line && *line; line = next) {
        if ((next = strchr(line, '\n'))) *next++ = 0;
        size_t n = strlen(line);
        if (n && line[n - 1] == '\r') line[n - 1] = 0;
        if (!strncmp(line, "mod ", 4)) {
            if (open) mod_withdrawn_add(w, &r);
            memset(&r, 0, sizeof r);
            char which[6] = "";
            open = sscanf(line + 4, "%64s %32s %15s %10s %5s", r.id, r.part, r.reason, r.date, which) == 5 &&
                   (!strcmp(which, "all") || !strcmp(which, "some"));
            if (!open) w->left++;
            if (!strcmp(r.part, "-")) r.part[0] = 0;
            r.some = !strcmp(which, "some");
        } else if (open && !strncmp(line, "version ", 8)) {
            mod_withdrawn_version(&r, line + 8);
        } else if (open && !strncmp(line, "note ", 5)) {
            char *space = strchr(line + 5, ' ');
            if (space) *space = 0, mod_withdrawn_note(&r, line + 5, space + 1);
        }
    }
    if (open) mod_withdrawn_add(w, &r);
}

// The file's new text (heap; NULL without memory): the records, then the lines of old (the text there now, or NULL)
// that are not a record's.
static inline char *mod_withdrawn_text(const ModWithdrawals *w, const char *old) {
    size_t cap = sizeof MOD_WITHDRAWN_HEAD + (old ? strlen(old) : 0) + 2;
    for (int i = 0; i < w->n; i++) {
        cap += 160;
        for (const char *p = w->r[i].versions; p && *p; p = strchr(p, '\n') + 1) cap += 8;
        for (const char *p = w->r[i].notes; p && *p; p = strchr(p, '\n') + 1) cap += 5;
        cap += (w->r[i].versions ? strlen(w->r[i].versions) : 0) + (w->r[i].notes ? strlen(w->r[i].notes) : 0);
    }
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    size_t len = (size_t)snprintf(out, cap, "%s", MOD_WITHDRAWN_HEAD);
    for (int i = 0; i < w->n; i++) {
        const ModWithdrawn *r = &w->r[i];
        len += (size_t)snprintf(out + len, cap - len, "mod %s %s %s %s %s\n", r->id, r->part[0] ? r->part : "-", r->reason, r->date,
                                r->some ? "some" : "all");
        for (const char *p = r->versions, *e; p && *p; p = e + 1)
            e = strchr(p, '\n'), len += (size_t)snprintf(out + len, cap - len, "version %.*s\n", (int)(e - p), p);
        for (const char *p = r->notes, *e; p && *p; p = e + 1)
            e = strchr(p, '\n'), len += (size_t)snprintf(out + len, cap - len, "note %.*s\n", (int)(e - p), p);
    }
    for (const char *p = old; p && *p;) {
        const size_t line = strcspn(p, "\r\n");
        const int head = line == sizeof MOD_WITHDRAWN_HEAD - 2 && !memcmp(p, MOD_WITHDRAWN_HEAD, line);
        if (line && !head && strncmp(p, "mod ", 4) && strncmp(p, "version ", 8) && strncmp(p, "note ", 5))
            len += (size_t)snprintf(out + len, cap - len, "%.*s\n", (int)line, p);
        p += line;
        p += strspn(p, "\r\n");
    }
    return out;
}

static inline int mod_withdrawn_names(const ModWithdrawn *r, const char *version) {
    const size_t n = strlen(version);
    for (const char *p = r->versions, *e; n && p && *p; p = e + 1) {
        e = strchr(p, '\n');
        if ((size_t)(e - p) == n && !memcmp(p, version, n)) return 1;
    }
    return 0;
}

// The record about an installed mod, or NULL: id its folder, group and part what its library.ini says of an entry in
// parts (empty for none), version the installed one. A record names its entry's id, and covers the entry's parts; a
// part's own record counts before it. The caller leaves out mods that did not come from the library or a web page.
static inline const ModWithdrawn *mod_withdrawn_match(const ModWithdrawals *w, const char *id, const char *group,
                                                      const char *part, const char *version) {
    const ModWithdrawn *whole = NULL;
    for (int i = 0; i < w->n; i++) {
        const ModWithdrawn *r = &w->r[i];
        if (strcmp(r->id, id) && strcmp(r->id, group)) continue;
        if (r->part[0] && strcmp(r->part, part)) continue;
        if (r->some && !mod_withdrawn_names(r, version)) continue;
        if (r->part[0]) return r;
        if (!whole) whole = r;
    }
    return whole;
}
