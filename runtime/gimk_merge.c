// The map's placement files of several content mods combined (docs/placement-files.md).
//
// gimmick/<zone>/arrangement_*.gimk say where each location box, FrontierNav sound, treasure, collection point, enemy
// spawn and so on of a zone is. Every one has the same layout: 'SPT ' (16 bytes), a 'GIMK' section (a 16-byte header:
// magic, u16 version, u16 count, u32 size = 16 + the records, u32) of 56-byte records, then a label section (the same
// header, its own magic) of fixed-size entries. A record's u32 at +52 is the index of its label; a record's u32 at +0
// is an instance id (0 in most files; numbered in the FrontierNav sound file). Several records may share a label (the
// boxes of one location), and a label is what the data tables find (a location row's key is the hash of its label).
//
// A content mod ships the whole file: the game's records and labels, some edited or moved, its own appended after the
// game's. So the unit two mods are compared by is the label with its records: a game label (by its position, which a
// mod keeps) one mod changes (its entry, or any of the game's records under it) is that mod's; two mods changing the
// same one: the higher keeps it whole and the lower's edits to it are left out (a line), never half of each. Records
// a mod only adds under a game label (a label can be a kind of record: every FrontierNav site's sound is under
// Se_FN_01) are additions, every mod's kept. Labels a mod appends are its own (two mods appending the very same entry
// with the same records: one copy). The game's records stay in the game's order; where a mod removes some of a
// label's records, the records after them move up. Records mods add come after the game's, and in a numbered file an
// added record whose instance id is another record's gets a free one.
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bdat_merge.h"

static int cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

#define REC 56
#define REC_LABEL 52
#define MAX_MODS BDAT_MODS_MAX

typedef struct {
    const uint8_t *top;   // 'SPT ' header (16 bytes)
    const uint8_t *h1, *h2;   // the section headers (16 bytes each)
    const uint8_t *rec;   // nrec records of REC bytes
    const uint8_t *ent;   // nent label entries of esz bytes
    uint32_t nrec, nent, esz;
    uint32_t *head, *nxt;   // per label its first record, per record the next of its label (NONE: no more); chain()
} Gimk;

#define NONE 0xFFFFFFFFu

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}
static void wr16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

// The entry size of a label section with no entries (an empty base a mod zone's engine serves), by its magic: the NPC
// and collection point files' 20 (a name, then the zone), the enemy spawn file's 152 (a spawn group), else 16 (a name).
static uint32_t empty_esz(const uint8_t *h2) {
    if (!memcmp(h2, "GMNP", 4) || !memcmp(h2, "GMIP", 4)) return 20;
    return memcmp(h2, "GMEP", 4) ? 16 : 152;
}

uint8_t *bdat_gimk_empty(const char magic[4], size_t *n) {
    uint8_t *b = calloc(1, 48);
    if (!b) return NULL;
    memcpy(b, "SPT ", 4);
    wr32(b + 4, 1);
    wr32(b + 8, 2);   // two sections
    memcpy(b + 16, "GIMK", 4);
    wr16(b + 20, 1);
    wr32(b + 24, 16);   // no records
    memcpy(b + 32, magic, 4);
    wr16(b + 36, memcmp(magic, "GMEP", 4) ? 1 : 5);   // the section's version: the enemy spawn file's is 5
    wr32(b + 40, 16);   // no labels
    *n = 48;
    return b;
}

static int parse(const uint8_t *b, size_t n, Gimk *g) {
    memset(g, 0, sizeof *g);
    if (!b || n < 0x30 || memcmp(b, "SPT ", 4) || memcmp(b + 0x10, "GIMK", 4)) return 0;
    uint32_t cnt = rd16(b + 0x16), size = rd32(b + 0x18);
    if (size != 16 + (uint64_t)REC * cnt || 0x10 + (uint64_t)size + 16 > n) return 0;
    const uint8_t *s2 = b + 0x10 + size;
    uint32_t n2 = rd16(s2 + 6), size2 = rd32(s2 + 8);
    if ((uint64_t)(s2 - b) + size2 != n || size2 < 16 || (n2 && (size2 - 16) % n2) || (!n2 && size2 != 16)) return 0;
    g->top = b;
    g->h1 = b + 0x10;
    g->rec = b + 0x20;
    g->nrec = cnt;
    g->h2 = s2;
    g->ent = s2 + 16;
    g->nent = n2;
    g->esz = n2 ? (size2 - 16) / n2 : empty_esz(s2);
    for (uint32_t i = 0; i < cnt; i++)
        if (rd32(g->rec + (size_t)i * REC + REC_LABEL) >= n2) return 0;   // a record whose label isn't there
    return 1;
}

static const uint8_t *rec_at(const Gimk *g, uint32_t i) { return g->rec + (size_t)i * REC; }
static uint32_t label_of(const Gimk *g, uint32_t i) { return rd32(rec_at(g, i) + REC_LABEL); }
static const uint8_t *ent_at(const Gimk *g, uint32_t k) { return g->ent + (size_t)k * g->esz; }

// A record equal to another but for its label index.
static int rec_eq(const uint8_t *a, const uint8_t *b) {
    return !memcmp(a, b, REC_LABEL) && !memcmp(a + REC_LABEL + 4, b + REC_LABEL + 4, REC - REC_LABEL - 4);
}

// Each label's records in file order as a chain (head, nxt), so the combine walks a label's records without scanning
// the whole file for each label: the enemy spawn file has about 1800 records under 840 labels. 0 when out of memory.
static int chain(Gimk *g) {
    g->head = malloc((size_t)(g->nent ? g->nent : 1) * sizeof *g->head);
    g->nxt = malloc((size_t)(g->nrec ? g->nrec : 1) * sizeof *g->nxt);
    if (!g->head || !g->nxt) return 0;
    for (uint32_t k = 0; k < g->nent; k++) g->head[k] = NONE;
    for (uint32_t i = g->nrec; i-- > 0;) {
        uint32_t k = label_of(g, i);
        g->nxt[i] = g->head[k];
        g->head[k] = i;
    }
    return 1;
}

static void unchain(Gimk *g) {
    free(g->head);
    free(g->nxt);
    g->head = g->nxt = NULL;
}

// Label k of a and label l of b: the same entry and the same records in the same order.
static int group_eq(const Gimk *a, uint32_t k, const Gimk *b, uint32_t l) {
    if (memcmp(ent_at(a, k), ent_at(b, l), a->esz)) return 0;
    uint32_t i = a->head[k], j = b->head[l];
    for (; i != NONE && j != NONE; i = a->nxt[i], j = b->nxt[j])
        if (!rec_eq(rec_at(a, i), rec_at(b, j))) return 0;
    return i == NONE && j == NONE;
}

// Mod m changes game label k: its entry, or the game's records under it (each, in order: one edited or missing).
// Records after the game's under k are additions, not changes.
static int changes(const Gimk *g, uint32_t k, const Gimk *m) {
    if (memcmp(ent_at(g, k), ent_at(m, k), g->esz)) return 1;
    for (uint32_t i = g->head[k], j = m->head[k]; i != NONE; i = g->nxt[i], j = m->nxt[j])
        if (j == NONE || !rec_eq(rec_at(g, i), rec_at(m, j))) return 1;
    return 0;
}

// An entry that is a name (16 printable bytes, zero-padded; in a 20-byte entry, then the zone): a label two mods
// meaning the same thing share.
static int named(const uint8_t *e, uint32_t esz) {
    if ((esz != 16 && esz != 20) || e[0] < 0x20 || e[0] >= 0x7f) return 0;
    size_t n = 0;
    while (n < 16 && e[n] >= 0x20 && e[n] < 0x7f) n++;
    for (size_t i = n; i < 16; i++)
        if (e[i]) return 0;
    return 1;
}

static int name_of(const uint8_t *e, uint32_t esz, char *out, size_t cap) {
    size_t n = 0;
    while (n < esz && n < 16 && e[n] >= 0x20 && e[n] < 0x7f) n++;
    if (n < 2 || (n < 16 && n < esz && e[n])) return snprintf(out, cap, "label");   // no name in the entry
    return snprintf(out, cap, "label \"%.*s\"", (int)n, (const char *)e);
}

typedef struct { uint8_t *p; size_t n, cap; } Out;

static int put(Out *o, const void *p, size_t n) {
    if (o->n + n > o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 4096;
        while (cap < o->n + n) cap *= 2;
        uint8_t *q = realloc(o->p, cap);
        if (!q) return 0;
        o->p = q;
        o->cap = cap;
    }
    memcpy(o->p + o->n, p, n);
    o->n += n;
    return 1;
}

static void say(BdatNote note, void *ctx, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void say(BdatNote note, void *ctx, const char *fmt, ...) {
    char line[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (note) note(ctx, line);
}

uint8_t *bdat_gimk_combine(const BdatInput *game, const BdatInput *mods, int n, size_t *out_n, BdatNote note, void *ctx,
                           char *why, size_t cap) {
    Gimk g, m[MAX_MODS];
    int used[MAX_MODS] = {0}, nused = 0;
    if (!parse(game->data, game->size, &g)) {
        snprintf(why, cap, "the game's file is not a placement file this reads");
        return NULL;
    }
    if (n > MAX_MODS) {
        snprintf(why, cap, "more than %d mods", MAX_MODS);
        return NULL;
    }
    for (int k = 0; k < n; k++) {
        if (!parse(mods[k].data, mods[k].size, &m[k]) || m[k].esz != g.esz || m[k].nent < g.nent ||
            memcmp(m[k].h1, g.h1, 6) || memcmp(m[k].h2, g.h2, 6)) {
            say(note, ctx, "left out: %s: its file is not the game's layout (or has fewer labels); not used",
                mods[k].name);
            continue;
        }
        used[k] = 1;
        nused++;
    }
    if (!nused || !used[0]) {   // the top mod's own copy can't be read as one: it is used whole, as without a merge
        snprintf(why, cap, "%s", nused ? "the top mod's file is not the game's layout" : "no mod's file can be used");
        return NULL;
    }
    int ok = 0;
    int *owner = NULL, *src_mod = NULL;   // owner: per game label, the mod whose it is; src: per added label, its mod
    uint32_t *src_lab = NULL, *cur = NULL, *ng = NULL, src_cap = 0, nent = g.nent, inplace = 0;
    Out recs = {0}, ents = {0}, o = {0};
    uint32_t changed[MAX_MODS] = {0}, lost[MAX_MODS] = {0}, added[MAX_MODS] = {0}, same[MAX_MODS] = {0},
             more[MAX_MODS] = {0};
    int chained = chain(&g);
    for (int x = 0; x < n; x++) chained &= !used[x] || chain(&m[x]);
    size_t nk = g.nent ? g.nent : 1;
    if (!chained || !(owner = malloc(nk * sizeof *owner)) || !(cur = malloc(nk * sizeof *cur)) ||
        !(ng = calloc(nk, sizeof *ng)))
        goto oom;
    // owner of each game label: the highest mod that changes it; the others' changes to it are left out
    for (uint32_t k = 0; k < g.nent; k++) {
        owner[k] = -1;
        for (int x = 0; x < n; x++) {
            if (!used[x] || !changes(&g, k, &m[x])) continue;
            if (owner[k] < 0) {
                owner[k] = x;
                changed[x]++;
            } else {
                lost[x]++;
                char nm[40];
                name_of(ent_at(&g, k), g.esz, nm, sizeof nm);
                say(note, ctx, "left out: %s: its changes to %s %u: %s changes it too", mods[x].name, nm, k,
                    mods[owner[k]].name);
            }
        }
    }
    for (uint32_t k = 0; k < g.nent; k++)
        if (!put(&ents, owner[k] >= 0 ? ent_at(&m[owner[k]], k) : ent_at(&g, k), g.esz)) goto oom;
    // the game's records in their places: an owned label's records are its owner's, in order (fewer: the rest are
    // dropped; more: the rest come after the game's records)
    for (uint32_t k = 0; k < g.nent; k++) cur[k] = owner[k] >= 0 ? m[owner[k]].head[k] : NONE;
    for (uint32_t i = 0; i < g.nrec; i++) {
        uint32_t k = label_of(&g, i);
        ng[k]++;
        if (owner[k] < 0) {
            if (!put(&recs, rec_at(&g, i), REC)) goto oom;
            continue;
        }
        if (cur[k] == NONE) continue;   // its owner has fewer records for it: this one is dropped
        const Gimk *w = &m[owner[k]];
        if (!put(&recs, rec_at(w, cur[k]), REC)) goto oom;
        cur[k] = w->nxt[cur[k]];
    }
    inplace = (uint32_t)(recs.n / REC);   // the records in the game's records' places
    for (uint32_t k = 0; k < g.nent; k++)   // an owner's further records for a game label
        for (uint32_t i = owner[k] >= 0 ? cur[k] : NONE; i != NONE; i = m[owner[k]].nxt[i])
            if (!put(&recs, rec_at(&m[owner[k]], i), REC)) goto oom;
    // records mods add under a game label, past its number of the game's records: after the game's records, every
    // mod's (an owner's are in its group), also of a mod whose edits to the game's records there were left out
    for (uint32_t k = 0; k < g.nent; k++)
        for (int x = 0; x < n; x++) {
            if (!used[x] || owner[k] == x) continue;
            uint32_t seen = 0;
            for (uint32_t i = m[x].head[k]; i != NONE; i = m[x].nxt[i]) {
                if (seen++ < ng[k]) continue;
                if (!put(&recs, rec_at(&m[x], i), REC)) goto oom;
                more[x]++;
            }
        }
    // the labels mods add, highest priority first: one copy of an entry two mods add alike; two different groups under
    // the same entry: the higher one's
    for (int x = 0; x < n; x++) {
        if (!used[x]) continue;
        for (uint32_t l = g.nent; l < m[x].nent; l++) {
            // an entry already added: the very same label and records once; a name (a location's, an NPC's) with other
            // records: the first one's; an entry that isn't a name (an enemy spawn group) with other records is
            // another label, kept
            int dup = -1, alike = 0;
            const uint8_t *e = ent_at(&m[x], l);
            for (uint32_t q = g.nent; q < nent && dup < 0; q++) {
                if (memcmp(ents.p + (size_t)q * g.esz, e, g.esz)) continue;
                alike = group_eq(&m[src_mod[q - g.nent]], src_lab[q - g.nent], &m[x], l);
                if (alike || named(e, g.esz)) dup = (int)q;
            }
            if (dup >= 0) {
                int src = src_mod[dup - (int)g.nent];
                char nm[40];
                name_of(e, g.esz, nm, sizeof nm);
                if (alike) {
                    same[x]++;
                } else {
                    lost[x]++;
                    say(note, ctx, "left out: %s: its added %s: %s adds it too, with other records", mods[x].name, nm,
                        src == x ? "it" : mods[src].name);
                }
                continue;
            }
            if (nent - g.nent == src_cap) {
                uint32_t c2 = src_cap ? src_cap * 2 : 64;
                int *a = realloc(src_mod, c2 * sizeof *a);
                if (!a) goto oom;
                src_mod = a;
                uint32_t *b = realloc(src_lab, c2 * sizeof *b);
                if (!b) goto oom;
                src_lab = b;
                src_cap = c2;
            }
            src_mod[nent - g.nent] = x;
            src_lab[nent - g.nent] = l;
            if (!put(&ents, e, g.esz)) goto oom;
            for (uint32_t i = m[x].head[l]; i != NONE; i = m[x].nxt[i]) {
                uint8_t r[REC];
                memcpy(r, rec_at(&m[x], i), REC);
                wr32(r + REC_LABEL, nent);
                if (!put(&recs, r, REC)) goto oom;
            }
            nent++;
            added[x]++;
        }
    }
    if (recs.n / REC > 0xffff || nent > 0xffff) {
        snprintf(why, cap, "more than 65535 records or labels");
        goto done;
    }
    // instance ids: where the game numbers its records (every id non-zero and its own), a record after the game's
    // whose id is already taken (by an earlier record, or 0) gets the next free one. Sorted by (id, place): a record
    // is taken exactly when it is not the first of its id, since a new id is past every id there is.
    {
        uint32_t nr = (uint32_t)(recs.n / REC), renumbered = 0, top = 0;
        uint64_t *by = malloc(((size_t)(g.nrec > nr ? g.nrec : nr) + 1) * sizeof *by);
        if (!by) goto oom;
        int numbered = g.nrec > 0;
        for (uint32_t i = 0; i < g.nrec; i++) {
            uint32_t id = rd32(rec_at(&g, i));
            if (id > top) top = id;
            by[i] = (uint64_t)id << 32 | i;
        }
        qsort(by, g.nrec, sizeof *by, cmp_u64);
        for (uint32_t i = 0; i < g.nrec && numbered; i++)
            numbered = (by[i] >> 32) != 0 && (!i || (by[i] >> 32) != (by[i - 1] >> 32));
        if (numbered) {
            for (uint32_t i = 0; i < nr; i++) {
                uint32_t id = rd32(recs.p + (size_t)i * REC);
                if (id > top) top = id;
                by[i] = (uint64_t)id << 32 | i;
            }
            qsort(by, nr, sizeof *by, cmp_u64);
            uint8_t *taken = calloc(nr + 1, 1);
            if (!taken) {
                free(by);
                goto oom;
            }
            for (uint32_t i = 0; i < nr; i++) {
                uint32_t id = (uint32_t)(by[i] >> 32);
                taken[(uint32_t)by[i]] = !id || (i && (by[i - 1] >> 32) == id);
            }
            for (uint32_t i = inplace; i < nr; i++) {   // new ids in the records' order
                if (!taken[i]) continue;
                if (top == 0xFFFFFFFFu) {
                    free(taken);
                    free(by);
                    snprintf(why, cap, "no instance id left for an added record");
                    goto done;
                }
                wr32(recs.p + (size_t)i * REC, ++top);
                renumbered++;
            }
            free(taken);
        }
        free(by);
        if (renumbered) say(note, ctx, "gimmick: %u added record(s) given instance ids of their own", renumbered);
    }
    for (int x = 0; x < n; x++)
        if (used[x])
            say(note, ctx,
                "gimmick: %s: %u label(s) changed, %u added, %u record(s) added to the game's labels, %u left out%s",
                mods[x].name, changed[x], added[x], more[x], lost[x],
                same[x] ? " (some added as another mod adds them)" : "");
    {
        uint8_t h[16];
        if (!put(&o, g.top, 16)) goto oom;
        memcpy(h, g.h1, 16);
        wr16(h + 6, (uint32_t)(recs.n / REC));
        wr32(h + 8, (uint32_t)(16 + recs.n));
        if (!put(&o, h, 16) || (recs.n && !put(&o, recs.p, recs.n))) goto oom;
        memcpy(h, g.h2, 16);
        wr16(h + 6, nent);
        wr32(h + 8, (uint32_t)(16 + ents.n));
        if (!put(&o, h, 16) || (ents.n && !put(&o, ents.p, ents.n))) goto oom;
    }
    ok = 1;
    *out_n = o.n;
    goto done;
oom:
    snprintf(why, cap, "out of memory");
done:
    unchain(&g);
    for (int x = 0; x < n; x++)
        if (used[x]) unchain(&m[x]);
    free(owner);
    free(cur);
    free(ng);
    free(src_mod);
    free(src_lab);
    free(recs.p);
    free(ents.p);
    if (!ok) {
        free(o.p);
        return NULL;
    }
    return o.p;
}

// ---- a mod's records and spawn groups put on a copy (docs/placement-files.md, "Records as JSON")

#define F_AT 8          // x, y, z, rx, ry, rz, then the three sizes: floats at +8 .. +40
#define TYPE_AT 44
#define KIND_AT 48
#define GROUP_ESZ 152   // the enemy spawn file's labels: spawn groups ('GMEP'), not names

// Labels that are names: 16 bytes, or 20 (a name, then the zone: the NPC and collection point files).
static int names_labels(const Gimk *g) { return g->esz == 16 || g->esz == 20; }
static int groups_labels(const Gimk *g) { return g->esz == GROUP_ESZ && !memcmp(g->h2, "GMEP", 4); }

int bdat_gimk_group_count(const uint8_t *b, size_t n) {
    Gimk g;
    return parse(b, n, &g) && groups_labels(&g) ? (int)g.nent : -1;
}

// The entry whose name (its first 16 bytes, zero-padded) is label, or -1.
static int64_t find_label(const uint8_t *ent, uint32_t nent, uint32_t esz, const char *label) {
    uint8_t want[16] = {0};
    memcpy(want, label, strlen(label));
    for (uint32_t k = 0; k < nent; k++)
        if (!memcmp(ent + (size_t)k * esz, want, 16)) return k;
    return -1;
}

int bdat_gimk_has_label(const uint8_t *b, size_t n, const char *label) {
    Gimk g;
    if (!parse(b, n, &g) || !names_labels(&g)) return -1;
    return strlen(label) <= 16 && find_label(g.ent, g.nent, g.esz, label) >= 0;
}

static void set_fields(uint8_t *rec, const BdatGimkRec *r) {
    for (int f = 0; f < 9; f++)
        if (r->set & 1u << f) {
            uint32_t v;
            memcpy(&v, &r->f[f], 4);
            wr32(rec + F_AT + 4 * f, v);
        }
    if (r->set & BDAT_GIMK_TYPE) wr32(rec + TYPE_AT, r->type);
    if (r->set & BDAT_GIMK_KIND) wr32(rec + KIND_AT, r->kind);
}

// A record with nothing to copy (a file with no records) is the fields given on zeros, so it must give all that places
// it and says what it is.
#define NEW_NEEDS (0x1C7u | BDAT_GIMK_KIND | BDAT_GIMK_TYPE)   // x, y, z, the three sizes, kind, type
static const uint8_t ZERO_REC[REC];

// A new record from template t: its script id (+0) and the u32 at +4 (an id some game records carry) cleared, so a
// copy is never what a story script or event asks for by number; under label k, fields as r gives.
static void new_record(uint8_t *q, const uint8_t *t, uint32_t k, const BdatGimkRec *r) {
    memcpy(q, t, REC);
    wr32(q, 0);
    wr32(q + 4, 0);
    wr32(q + REC_LABEL, k);
    set_fields(q, r);
}

uint8_t *bdat_gimk_apply(const uint8_t *base, size_t n, const BdatGimkEdits *e, size_t *out_n, char *why, size_t cap) {
    Gimk g;
    if (!parse(base, n, &g)) {
        snprintf(why, cap, "the placement file can't be read");
        return NULL;
    }
    int nr = e->nrec, ng = e->ngrp;
    int by_label = 0;   // a group's points are records too: only the others need names
    for (int i = 0; i < nr; i++) by_label += e->rec[i].group < 0;
    if (by_label && !names_labels(&g)) {
        snprintf(why, cap, "its labels are not names, so it takes no records by label%s",
                 groups_labels(&g) ? " (its labels are spawn groups: add \"groups\")" : "");
        return NULL;
    }
    if (ng && !groups_labels(&g)) {
        snprintf(why, cap, "\"groups\" are for the enemy spawn file only (its labels are spawn groups)");
        return NULL;
    }
    // each object adds at most one record and one label, each group one label: refused before any work when even
    // that could be more than the file holds
    if ((size_t)g.nrec + (size_t)nr > 0xFFFF || (size_t)g.nent + (size_t)nr + (size_t)ng > 0xFFFF) {
        snprintf(why, cap, "more than 65535 records or labels");
        return NULL;
    }
    // records and entries as arrays to grow: at most one new record per object, one new entry per object or group
    size_t nrec = g.nrec, nent = g.nent;
    uint8_t *rec = malloc(((size_t)g.nrec + (size_t)nr + 1) * REC);
    uint8_t *ent = malloc(((size_t)g.nent + (size_t)nr + (size_t)ng + 1) * g.esz);
    uint8_t *made = calloc((size_t)g.nent + (size_t)nr + (size_t)ng + 1, 1);   // labels these objects added
    uint32_t *gk = calloc((size_t)ng + 1, sizeof *gk);                     // each group's label
    uint8_t *o = NULL;
    if (!rec || !ent || !made || !gk) {
        snprintf(why, cap, "out of memory");
        goto done;
    }
    memcpy(rec, g.rec, (size_t)g.nrec * REC);
    memcpy(ent, g.ent, (size_t)g.nent * g.esz);
    for (int x = 0; x < ng; x++) {   // the groups: a copy of the group named (none: zeros), the words given set
        const BdatGimkGroup *gr = &e->grp[x];
        if (gr->like == BDAT_GIMK_NO_LIKE && g.nent) {
            snprintf(why, cap, "group %d (%s): no \"like\": the group it is a copy of, by its number from 0", x + 1,
                     gr->name);
            goto done;
        }
        if (gr->like == BDAT_GIMK_NO_LIKE && (!gr->nenemies || !gr->has[6])) {
            snprintf(why, cap, "group %d (%s): a new one in a file with no groups needs \"enemies\" and \"count\"",
                     x + 1, gr->name);
            goto done;
        }
        if (gr->like != BDAT_GIMK_NO_LIKE && gr->like >= g.nent) {
            snprintf(why, cap, "group %d (%s): \"like\" %u is past the file's %u groups", x + 1, gr->name, gr->like,
                     g.nent);
            goto done;
        }
        uint8_t *q = ent + nent * g.esz;
        if (gr->like == BDAT_GIMK_NO_LIKE) memset(q, 0, g.esz);
        else memcpy(q, ent + (size_t)gr->like * g.esz, g.esz);
        if (gr->nenemies) memset(q, 0, 24);   // the three (enemy, rate) pairs: the ones given, the rest none
        for (int w = 0; w < BDAT_GIMK_WORDS; w++)
            if (gr->has[w]) wr32(q + 4 * w, gr->word[w]);
        gk[x] = (uint32_t)nent;
        made[nent++] = 1;
    }
    for (int i = 0; i < nr; i++) {
        const BdatGimkRec *r = &e->rec[i];
        if (r->set & BDAT_GIMK_LIKE && r->like >= g.nrec) {
            snprintf(why, cap, "record %d: \"like\" %u is past the file's %u records", i + 1, r->like, g.nrec);
            goto done;
        }
        if (r->group >= 0) {   // a point of a group: a copy of the "like" group's first point (or the record named)
            const BdatGimkGroup *gr = &e->grp[r->group];
            const uint8_t *t = NULL;
            if (r->set & BDAT_GIMK_LIKE) t = g.rec + (size_t)r->like * REC;
            for (uint32_t q = 0; !t && q < g.nrec; q++)
                if (label_of(&g, q) == gr->like) t = rec_at(&g, q);
            if (!t && (gr->like == BDAT_GIMK_NO_LIKE || !g.nrec)) {   // no record to copy (a file with no groups,
                                                                      // or none with records): its points on zeros
                if ((r->set & NEW_NEEDS) != NEW_NEEDS) {
                    int pt = 1;   // its number among its group's points
                    for (int j = 0; j < i; j++) pt += e->rec[j].group == r->group;
                    snprintf(why, cap, "group %d (%s), point %d: a new one in a file with no records needs x, y, z, "
                             "size (three), kind and type", r->group + 1, gr->name, pt);
                    goto done;
                }
                t = ZERO_REC;
            }
            if (!t) {
                snprintf(why, cap, "group %d (%s): game group %u has no point to copy; give \"like\" in its points",
                         r->group + 1, gr->name, gr->like);
                goto done;
            }
            new_record(rec + nrec * REC, t, gk[r->group], r);
            nrec++;
            continue;
        }
        if (r->made && memcmp(g.h2, "GMLD", 4)) {
            snprintf(why, cap, "record %d: \"@label:\" is for the location file (locationdata) only", i + 1);
            goto done;
        }
        int64_t k = find_label(ent, (uint32_t)nent, g.esz, r->label);
        // a new location's label: never one the file has, nor one with its key (its hash, which finds the location's row)
        for (uint32_t q = 0; r->made && q < g.nent; q++) {
            const char *had = (const char *)ent + (size_t)q * g.esz;
            if (bdat_merge_name_hash(had, strnlen(had, 16)) != bdat_merge_name_hash(r->label, strlen(r->label))) continue;
            snprintf(why, cap, "record %d: its \"@label:\" comes out as %s, whose key is that of the file's label "
                     "\"%.16s\"; give it another name", i + 1, r->label, had);
            goto done;
        }
        if (r->set & BDAT_GIMK_ZONE && (g.esz != 20 || (k >= 0 && !made[k]))) {
            if (g.esz != 20) snprintf(why, cap, "label \"%s\": \"zone\" is only for a file whose labels carry one "
                                      "(npcpopdata, itempopdata)", r->label);
            else snprintf(why, cap, "label \"%s\" is in the file: \"zone\" is only for a new label", r->label);
            goto done;
        }
        if (r->set & BDAT_GIMK_ZONE && k >= 0 && rd32(ent + (size_t)k * g.esz + 16) != r->zone) {
            snprintf(why, cap, "label \"%s\": \"zone\" %u, but the label has %u", r->label, r->zone,
                     rd32(ent + (size_t)k * g.esz + 16));
            goto done;
        }
        if (k >= 0 && !made[k]) {   // a label the file has: its records (or the index-th) get the fields given
            int seen = 0, hit = 0;
            for (size_t q = 0; q < nrec; q++) {
                if (rd32(rec + q * REC + REC_LABEL) != (uint32_t)k) continue;
                if (r->index < 0 || r->index == seen) {
                    set_fields(rec + q * REC, r);
                    hit = 1;
                }
                seen++;
            }
            if (!hit) {
                if (seen) snprintf(why, cap, "label \"%s\" has no record %d (it has %d)", r->label, r->index, seen);
                else snprintf(why, cap, "label \"%s\" has no records", r->label);
                goto done;
            }
            continue;
        }
        if (!g.nrec && (r->set & NEW_NEEDS) != NEW_NEEDS) {   // nothing to copy: the fields given are all of it
            snprintf(why, cap, "record %d (label \"%s\"): a new one in a file with no records needs x, y, z, size "
                     "(three), kind and type", i + 1, r->label);
            goto done;
        }
        if ((r->set & 7u) != 7u) {   // a record of its own needs its place
            snprintf(why, cap, "label \"%s\" is not in the file: a new one needs x, y and z", r->label);
            goto done;
        }
        if (k < 0) {   // a new label: its entry is the last entry with this name (a 20-byte one keeps its zone); in a
                       // file with no labels the name on zeros, a 20-byte one then the file's zone; "zone" given: that
            uint8_t *q = ent + nent * g.esz;
            k = (int64_t)nent;
            if (g.nent) memcpy(q, ent + (g.nent - 1) * (size_t)g.esz, g.esz);
            else memset(q, 0, g.esz);
            memset(q, 0, 16);
            memcpy(q, r->label, strlen(r->label));
            if (!g.nent && g.esz == 20) wr32(q + 16, e->zone);
            if (r->set & BDAT_GIMK_ZONE) wr32(q + 16, r->zone);
            made[nent++] = 1;
        }
        // a copy of the record named, or of the file's last one (none: zeros), under the label, placed as given
        new_record(rec + nrec * REC,
                   !g.nrec ? ZERO_REC : g.rec + (size_t)(r->set & BDAT_GIMK_LIKE ? r->like : g.nrec - 1) * REC,
                   (uint32_t)k, r);
        nrec++;
    }
    if (nrec > 0xFFFF || nent > 0xFFFF) {
        snprintf(why, cap, "more than 65535 records or labels");
        goto done;
    }
    {
        size_t s1 = 16 + nrec * REC, s2 = 16 + nent * g.esz;
        *out_n = 0x10 + s1 + s2;
        if (!(o = malloc(*out_n))) {
            snprintf(why, cap, "out of memory");
            goto done;
        }
        memcpy(o, g.top, 0x10);
        memcpy(o + 0x10, g.h1, 16);
        wr16(o + 0x16, (uint32_t)nrec);
        wr32(o + 0x18, (uint32_t)s1);
        memcpy(o + 0x20, rec, nrec * REC);
        uint8_t *h2 = o + 0x10 + s1;
        memcpy(h2, g.h2, 16);
        wr16(h2 + 6, (uint32_t)nent);
        wr32(h2 + 8, (uint32_t)s2);
        memcpy(h2 + 16, ent, nent * g.esz);
    }
done:
    free(rec);
    free(ent);
    free(made);
    free(gk);
    return o;
}

uint8_t *bdat_gimk_build(const BdatInput *game, const BdatInput *mods, const BdatGimkEdits *edits, int n,
                         size_t *out_n, BdatNote note, void *ctx, char *why, size_t cap) {
    if (n < 1 || n > MAX_MODS) {
        snprintf(why, cap, "%d mods", n);
        return NULL;
    }
    BdatInput in[MAX_MODS];
    uint8_t *made[MAX_MODS] = {0}, *out = NULL;
    int nin = 0;
    for (int k = 0; k < n; k++) {
        in[nin] = mods[k];
        if (edits && (edits[k].nrec || edits[k].ngrp)) {
            size_t mn = 0;
            char w[300] = "";
            made[k] = bdat_gimk_apply(mods[k].data ? mods[k].data : game->data,
                                      mods[k].data ? mods[k].size : game->size, &edits[k], &mn, w, sizeof w);
            if (!made[k]) {   // as a JSON table that can't be used: its records left out, the mod's whole copy kept
                say(note, ctx, "left out: %s: its records: %s", mods[k].name, w);
                if (!mods[k].data) continue;   // nothing else of it: not in the combine
            } else {
                in[nin].data = made[k];
                in[nin].size = mn;
            }
        }
        if (in[nin].data) nin++;
    }
    if (!nin) snprintf(why, cap, "no mod's file or records can be used");
    else out = bdat_gimk_combine(game, in, nin, out_n, note, ctx, why, cap);
    for (int k = 0; k < n; k++) free(made[k]);
    return out;
}
