// Collision for game models placed by reference: see map_place_coli.h.
//
// The game's region collision files (map/mapcoli/<region>_grd.wihkar, a Havok tagfile in a '1RAS' archive: see
// runtime/map_overlay.c, "Collision") hold a few static bodies at the origin, one per kind of collision (ground, wall
// and two the game uses for other queries; the body's filter word says which). Each body's shape is an
// hknpCompoundShape whose instances (64 bytes each: rotation quaternion, translation, flags u8 at +28, scale, shape tag
// u16 at +44, u16 at +46, a relative pointer at +48 to an hknpMeshShape, user data u64 at +56) place shared meshes in
// the world. A prop's collision is instanced like its model: every render instance of a map prop has collision
// instances whose translation is the render instance's position (the same float values in the game's files; the match
// allows MAP_PLACE_SAME_SPOT, 5 cm, for rounding), the same meshes each time. Several props of
// a group can share one origin (parts of one building); their collision instances are told apart by bounds: each
// goes to the instance whose bounds sphere its box fits best (center distance plus the difference between the radius
// and the box's half-diagonal).
//
// A placed copy's collision: for each body kind, the source instances at the copied instance's position that are its
// own, built into a compound of their own in the prop's frame (translations taken relative to the source position,
// scaled with the copy), and a static body at the copy's spot, turned by its yaw, whose shape is that compound.
// Placements of one prop (from one group, at one scale) share their compounds; a mesh is copied once however many
// compounds use it, its bytes as they are (a mesh shape is one block that refers to its parts by relative offsets
// only and holds no pointer field), at the same offset modulo 64 as in its file. A compound's header is worked out
// rather than copied: shape key bits = the bit length of its instance count, estimated key count = the sum of
// 2^(each mesh's key bits), its box over the instances' boxes and the radius half that box's diagonal, a 4-wide
// bounding tree over the instances (in their source order, split in four until a node holds 4 or fewer). The values
// the game's own compounds hold in the other fields (instance flags 0x60, mutable 1, the tree's compact and type
// bytes) are written as constants. The type numbers come from the source file: its type table must be the target's
// (every region file of the game has the same one).
//
// The bodies' records are the game's static body layout (tools/havok_tag.py body_record): shape, filter (the source
// body's), name (the target file's body of the same name, else none), position, orientation, the static values.
#include "map_place_coli.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "map_place.h"

// The numbers are worked out in double and rounded to float only where stored, without fused multiply-adds, so
// tools/map_pieces.py place_coli gets the same bytes.
#pragma STDC FP_CONTRACT OFF

#define BODY 176          // a body record (hknpPhysicsSystemData::ExtendedBodyCinfo)
#define INST 64           // a compound's instance
#define CNODE 128         // a bounding tree node
#define COMPOUND 192      // a compound shape's header
#define CDATA 88          // its tree (hknpCompoundShapeData)
#define MESH_MAX (16u << 20)   // one mesh's block
#define FMAX 3.40282e38f
static const char BODY_TYPE[] = "hknpPhysicsSystemData::ExtendedBodyCinfo";
static const char COMPOUND_TYPE[] = "hknpCompoundShape";
static const char MESH_TYPE[] = "hknpMeshShape";

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t rd64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static int32_t rdi32(const uint8_t *p) { int32_t v; memcpy(&v, p, 4); return v; }
static float rdf(const uint8_t *p) { float v; memcpy(&v, p, 4); return v; }
static void wr16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }
static void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void wr64(uint8_t *p, uint64_t v) { memcpy(p, &v, 8); }
static void wrf(uint8_t *p, float v) { memcpy(p, &v, 4); }
static int in(uint64_t n, int64_t at, uint64_t len) { return at >= 0 && (uint64_t)at <= n && len <= n - (uint64_t)at; }

typedef struct { uint8_t *d; size_t n, cap; } Buf;
static int put(Buf *b, const void *src, size_t len, size_t align, size_t *at) {   // 0 out of memory
    size_t a = (b->n + align - 1) / align * align;
    if (a + len > b->cap) {
        size_t c = b->cap ? b->cap : 4096;
        while (c < a + len) c *= 2;
        uint8_t *q = realloc(b->d, c);
        if (!q) return 0;
        b->d = q;
        b->cap = c;
    }
    memset(b->d + b->n, 0, a - b->n);
    if (src) memcpy(b->d + a, src, len);
    else memset(b->d + a, 0, len);
    b->n = a + len;
    if (at) *at = a;
    return 1;
}
static int put4(Buf *b, uint32_t a, uint32_t c, uint32_t d, uint32_t e) {   // a 16-byte item or pointer entry
    uint8_t q[16];
    wr32(q, a);
    wr32(q + 4, c);
    wr32(q + 8, d);
    wr32(q + 12, e);
    return put(b, q, 16, 1, NULL);
}

// ---- the type table (TYPE: TST1 type-name strings, TNA1 a name per type, TBDY sizes and parents)
typedef struct {
    uint32_t n;
    const char **name;    // into TST1 (NUL-terminated there)
    int64_t *size;        // -1 not given
    uint32_t *parent;
} Types;

static int varint(const uint8_t *b, uint64_t n, uint64_t *o, uint64_t *v) {   // tools/map_pieces.py _varint
    if (*o >= n) return 0;
    uint8_t x = b[*o];
    int more;
    uint64_t r;
    if (!(x & 0x80)) more = 0, r = x;
    else if ((x & 0xC0) == 0x80) more = 1, r = x & 0x3F;
    else if ((x & 0xE0) == 0xC0) more = 2, r = x & 0x1F;
    else if ((x & 0xF8) == 0xE0) more = 3, r = x & 0x07;
    else if ((x & 0xF8) == 0xE8) more = 4, r = x & 0x07;
    else if ((x & 0xF8) == 0xF0) more = 7, r = x & 0x07;
    else return 0;
    if (*o + 1 + more > n) return 0;
    for (int i = 0; i < more; i++) r = r << 8 | b[*o + 1 + i];
    if (more == 7) r = (uint64_t)(x & 0x07) << 56 | (r & 0x00ffffffffffffffull);
    *o += 1 + more;
    *v = r;
    return 1;
}

static const uint8_t *type_sub(const MapColiFile *f, const char *tag, uint64_t *n) {
    for (uint64_t o = 8; o + 8 <= f->type_n;) {
        const uint8_t *s = f->type + o;
        uint64_t sz = ((uint32_t)s[0] << 24 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 8 | s[3]) & 0x3fffffffu;
        if (sz < 8 || o + sz > f->type_n) return NULL;
        if (!memcmp(s + 4, tag, 4)) {
            *n = sz - 8;
            return s + 8;
        }
        o += sz;
    }
    return NULL;
}

static void types_free(Types *t) {
    free(t->name);
    free(t->size);
    free(t->parent);
    memset(t, 0, sizeof *t);
}

// 1 read, 0 not a table this reads, -1 out of memory.
static int types_read(const MapColiFile *f, Types *t) {
    memset(t, 0, sizeof *t);
    uint64_t tn, an, bn, o = 0, n;
    const uint8_t *ts = type_sub(f, "TST1", &tn), *na = type_sub(f, "TNA1", &an), *bd = type_sub(f, "TBDY", &bn);
    if (!ts || !na || !bd || !varint(na, an, &o, &n) || !n || n > 65536) return 0;
    uint32_t ns = 0;   // TST1's strings, numbered: each ends in a NUL (the section is padded after the last)
    for (uint64_t i = 0; i < tn; i++) ns += !ts[i];
    if (!ns) return 0;
    const char **str = malloc(sizeof *str * ns);
    t->n = (uint32_t)n;
    t->name = calloc(n, sizeof *t->name);
    t->size = malloc(sizeof *t->size * n);
    t->parent = calloc(n, sizeof *t->parent);
    if (!str || !t->name || !t->size || !t->parent) {
        free(str);
        types_free(t);
        return -1;
    }
    for (uint64_t i = 0, k = 0, at = 0; i < tn; i++)
        if (!ts[i]) str[k++] = (const char *)ts + at, at = i + 1;
    int ok = 1;
    for (uint32_t i = 0; i < n; i++) t->size[i] = -1;
    for (uint32_t i = 1; i < n && ok; i++) {
        uint64_t k, nt = 0, x;
        ok = varint(na, an, &o, &k) && k < ns && varint(na, an, &o, &nt) && nt < 256;
        if (ok) t->name[i] = str[k];
        for (uint64_t j = 0; j < 2 * nt && ok; j++) ok = varint(na, an, &o, &x);
    }
    for (o = 0; ok && o < bn;) {   // as tools/map_pieces.py body_array reads it
        uint64_t ti, p, fl, x, m;
        ok = varint(bd, bn, &o, &ti);
        if (!ok || !ti) continue;
        ok = ti < n && varint(bd, bn, &o, &p) && p < n && varint(bd, bn, &o, &fl);
        if (!ok) break;
        t->parent[ti] = (uint32_t)p;
        for (int bit = 1; bit <= 4 && ok; bit <<= 1)
            if (fl & (uint64_t)bit) ok = varint(bd, bn, &o, &x);
        if (ok && fl & 8) {
            ok = varint(bd, bn, &o, &x) && varint(bd, bn, &o, &m);
            t->size[ti] = (int64_t)x;
        }
        if (ok && fl & 16) ok = varint(bd, bn, &o, &x);
        if (ok && fl & 32) {
            ok = varint(bd, bn, &o, &m);
            for (uint64_t j = 0; j < m && ok; j++) {
                uint64_t ff;
                ok = varint(bd, bn, &o, &x) && varint(bd, bn, &o, &ff);
                if (ok && ff & 0x80) ok = varint(bd, bn, &o, &x);
                if (ok) ok = varint(bd, bn, &o, &x) && varint(bd, bn, &o, &x);
            }
        }
        if (ok && fl & 64) {
            ok = varint(bd, bn, &o, &m) && m < (1u << 20);
            for (uint64_t j = 0; j < 2 * m && ok; j++) ok = varint(bd, bn, &o, &x);
        }
        if (ok && fl & 128) ok = varint(bd, bn, &o, &x);
    }
    free(str);
    if (!ok) types_free(t);
    return ok;
}

static int named(const Types *t, uint32_t ti, const char *name) {
    return ti && ti < t->n && t->name[ti] && !strcmp(t->name[ti], name);
}

// The body array of f: (item, offset, count), the first item whose type is named BODY_TYPE; its element size from the
// type's (or a parent's) size. 0 when there is none.
static int body_array(const MapColiFile *f, const Types *t, uint32_t *item, uint64_t *off, uint32_t *count,
                      int64_t *esize) {
    uint32_t ti = 0;
    for (uint32_t i = 1; i < t->n && !ti; i++)
        if (named(t, i, BODY_TYPE)) ti = i;
    if (!ti) return 0;
    uint32_t es = ti;
    for (int g = 0; t->size[es] < 0 && t->parent[es] && g < 64; g++) es = t->parent[es];
    for (uint32_t k = 1; k < f->nitems; k++)
        if ((rd32(f->items + 12ull * k) & 0xffffff) == ti) {
            *item = k;
            *off = rd32(f->items + 12ull * k + 4);
            *count = rd32(f->items + 12ull * k + 8);
            *esize = t->size[es];
            return in(f->data_n, (int64_t)*off, (uint64_t)*count * BODY);
        }
    return 0;
}

// The pointer field at data offset off: its patch type, or 0 when none is listed there.
static uint32_t field_type(const MapColiFile *f, uint64_t off) {
    uint64_t lo = 0, hi = f->nfields, key = off << 32;
    while (lo < hi) {
        uint64_t mid = lo + (hi - lo) / 2;
        if (f->fields[mid] < key) lo = mid + 1;
        else hi = mid;
    }
    return lo < f->nfields && f->fields[lo] >> 32 == off ? (uint32_t)f->fields[lo] : 0;
}
static int field_in(const MapColiFile *f, uint64_t lo_off, uint64_t hi_off) {   // a pointer field in [lo_off, hi_off)
    uint64_t lo = 0, hi = f->nfields, key = lo_off << 32;
    while (lo < hi) {
        uint64_t mid = lo + (hi - lo) / 2;
        if (f->fields[mid] < key) lo = mid + 1;
        else hi = mid;
    }
    return lo < f->nfields && (f->fields[lo] >> 32) < hi_off;
}

// A body's name: the C string of the item its name field names (NULL when it has none or it doesn't read).
static const char *body_name(const MapColiFile *f, uint64_t rec, size_t *len) {
    uint64_t nm = rd64(f->data + rec + 24) & 0xffffffffu;
    if (!nm || nm >= f->nitems) return NULL;
    uint64_t at = rd32(f->items + 12 * nm + 4), cnt = rd32(f->items + 12 * nm + 8);
    if (!in(f->data_n, (int64_t)at, cnt) || cnt > 256) return NULL;
    const uint8_t *z = memchr(f->data + at, 0, cnt);
    *len = z ? (size_t)(z - (f->data + at)) : cnt;
    return (const char *)f->data + at;
}

// ---- a source file: its items in offset order, its bodies' compounds, the meshes looked at
typedef struct {
    int ok;                          // a compound at the origin whose parts read
    uint64_t ia;                     // its instances
    uint32_t cnt, filter;
    const char *name;
    size_t name_len;
    uint32_t w_compound, w_inst, w_data, w_nodes;   // the items' type | flags words
} SrcBody;
typedef struct {
    uint64_t mo, end;
    int ok;
    double lo[3], hi[3];             // its own box (the top tree's root)
    uint8_t keybits;
    int64_t tail_at;                 // where its copy is in the tail (-1 not copied)
    uint32_t first, last;            // its items: ord[first .. last)
} Mesh;
typedef struct {
    const MapColiFile *f;
    int state;                       // 0 not read, 1 read
    uint32_t *ord;                   // item numbers by data offset (then number)
    SrcBody *body;
    uint32_t nbody;
    Mesh *mesh;
    int nmesh, mesh_cap;
} Src;

static int i64_cmp(const void *a, const void *b) {
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return x < y ? -1 : x > y;
}

// the file ord_cmp sorts the items of: one sort at a time, as map_place_coli runs only under runtime/map_overlay.c's
// build lock (and in single-threaded tests)
static const MapColiFile *sort_f;
static int ord_cmp(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    uint32_t ox = rd32(sort_f->items + 12ull * x + 4), oy = rd32(sort_f->items + 12ull * y + 4);
    return ox != oy ? (ox < oy ? -1 : 1) : (x < y ? -1 : x > y);
}
static uint32_t ord_at(const Src *s, uint64_t off) {   // the first ord entry at or after off
    uint32_t lo = 0, hi = s->f->nitems - 1;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (rd32(s->f->items + 12ull * s->ord[mid] + 4) < off) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}
static uint32_t item_word(const Src *s, uint64_t off) {   // the type | flags word of the first item at off; 0 none
    uint32_t i = ord_at(s, off);
    return i < s->f->nitems - 1 && rd32(s->f->items + 12ull * s->ord[i] + 4) == off
               ? rd32(s->f->items + 12ull * s->ord[i])
               : 0;
}

static void src_free(Src *s) {
    free(s->ord);
    free(s->body);
    free(s->mesh);
}

// 1 read, 0 not a layout this reads (why set), -1 out of memory.
static int src_read(Src *s, const Types *t, char *why, size_t cap) {
    const MapColiFile *f = s->f;
    uint32_t item, cnt;
    uint64_t boff;
    int64_t es;
    if (f->nitems < 2) {
        snprintf(why, cap, "no items");
        return 0;
    }
    s->ord = malloc(sizeof *s->ord * (f->nitems - 1));
    if (!s->ord) return -1;
    for (uint32_t k = 1; k < f->nitems; k++) s->ord[k - 1] = k;
    sort_f = f;
    qsort(s->ord, f->nitems - 1, sizeof *s->ord, ord_cmp);
    if (!body_array(f, t, &item, &boff, &cnt, &es) || es != BODY) {
        snprintf(why, cap, "no body array of %d-byte records", BODY);
        return 0;
    }
    s->body = calloc(cnt ? cnt : 1, sizeof *s->body);
    if (!s->body) return -1;
    s->nbody = cnt;
    for (uint32_t b = 0; b < cnt; b++) {
        SrcBody *sb = &s->body[b];
        const uint8_t *r = f->data + boff + (uint64_t)BODY * b;
        uint64_t k = rd64(r) & 0xffffffffu;
        if (!k || k >= f->nitems || !named(t, rd32(f->items + 12 * k) & 0xffffff, COMPOUND_TYPE)) continue;
        int origin = 1;   // the game's bodies sit at the origin unturned; the instances are in world space
        for (int q = 0; q < 3; q++) origin &= rdf(r + 48 + 4 * q) == 0.0f;
        origin &= rdf(r + 64) == 0.0f && rdf(r + 68) == 0.0f && rdf(r + 72) == 0.0f && rdf(r + 76) == 1.0f;
        uint64_t o = rd32(f->items + 12 * k + 4);
        if (!origin || !in(f->data_n, (int64_t)o, COMPOUND)) continue;
        int64_t ia = (int64_t)((uint64_t)(o + 72) + rd64(f->data + o + 72));   // (added unsigned: wraps, never UB)
        int32_t n = rdi32(f->data + o + 80), free_ = rdi32(f->data + o + 88);
        int64_t da = (int64_t)((uint64_t)(o + 176) + rd64(f->data + o + 176));
        if (n < 0 || free_ != -1 || rd32(f->data + o + 92) != (uint32_t)n || !in(f->data_n, ia, (uint64_t)n * INST) ||
            !in(f->data_n, da, CDATA))
            continue;
        int64_t na = da < 0 ? -1 : (int64_t)((uint64_t)da + 56 + rd64(f->data + da + 56));
        sb->w_compound = rd32(f->items + 12 * k);
        sb->w_inst = item_word(s, (uint64_t)ia);
        sb->w_data = item_word(s, (uint64_t)da);
        sb->w_nodes = na >= 0 ? item_word(s, (uint64_t)na) : 0;
        if (!sb->w_inst || !sb->w_data || !sb->w_nodes) continue;
        sb->ok = 1;
        sb->ia = (uint64_t)ia;
        sb->cnt = (uint32_t)n;
        sb->filter = rd32(r + 16);
        sb->name = body_name(f, boff + (uint64_t)BODY * b, &sb->name_len);
    }
    return 1;
}

// The mesh shape at mo, read once: NULL out of memory (a mesh that doesn't read comes back with ok 0). The pointer
// is good until the next call (the list may grow).
static Mesh *mesh_at(Src *s, const Types *t, uint64_t mo) {
    for (int i = 0; i < s->nmesh; i++)
        if (s->mesh[i].mo == mo) return &s->mesh[i];
    if (s->nmesh == s->mesh_cap) {
        int c = s->mesh_cap ? 2 * s->mesh_cap : 64;
        Mesh *q = realloc(s->mesh, sizeof *q * (size_t)c);
        if (!q) return NULL;
        s->mesh = q;
        s->mesh_cap = c;
    }
    Mesh *m = &s->mesh[s->nmesh++];
    memset(m, 0, sizeof *m);
    m->mo = mo;
    m->tail_at = -1;
    const MapColiFile *f = s->f;
    const uint8_t *d = f->data;
    uint32_t first = ord_at(s, mo), nord = f->nitems - 1, is_mesh = 0;
    for (uint32_t i = first; i < nord && rd32(f->items + 12ull * s->ord[i] + 4) == mo && !is_mesh; i++)
        if (named(t, rd32(f->items + 12ull * s->ord[i]) & 0xffffff, MESH_TYPE)) is_mesh = 1;
    if (!is_mesh || !in(f->data_n, (int64_t)mo, 160) || d[mo + 28] > 32 || rd64(d + mo + 152)) return m;
    // its parts (start, length): the shape, its tag table, top tree and sections, and each section's four arrays
    uint32_t nodes = rd32(d + mo + 128), secs = rd32(d + mo + 148);
    int64_t gs = (int64_t)(mo + 144) + rdi32(d + mo + 144);
    if (nodes < 2 || secs > 4096 || !in(f->data_n, gs, 64ull * secs)) return m;
    int ns = 0;
    int64_t *st = malloc(sizeof *st * (4 + 4 * (size_t)secs));
    uint64_t *len = malloc(sizeof *len * (4 + 4 * (size_t)secs));
    if (!st || !len) {
        free(st);
        free(len);
        s->nmesh--;
        return NULL;
    }
    st[ns] = (int64_t)mo, len[ns++] = 160;
    st[ns] = (int64_t)(mo + 112) + rdi32(d + mo + 112), len[ns++] = 8ull * rd32(d + mo + 116);
    st[ns] = (int64_t)(mo + 120) + rdi32(d + mo + 120), len[ns++] = (uint64_t)CNODE * nodes;
    st[ns] = gs, len[ns++] = 64ull * secs;
    static const uint32_t unit[4] = {28, 4, 1, 1};
    for (uint32_t g = 0; g < secs; g++)
        for (int a = 0; a < 4; a++) {
            uint64_t e = (uint64_t)gs + 64ull * g + 8ull * a;
            st[ns] = (int64_t)e + rdi32(d + e), len[ns++] = (uint64_t)unit[a] * rd32(d + e + 4);
        }
    // the block: from mo to the first item after it that isn't one of its parts (looked up in the starts, sorted)
    int64_t *sorted = malloc(sizeof *sorted * (size_t)ns);
    if (!sorted) {
        free(st);
        free(len);
        s->nmesh--;
        return NULL;
    }
    memcpy(sorted, st, sizeof *sorted * (size_t)ns);
    qsort(sorted, (size_t)ns, sizeof *sorted, i64_cmp);
    uint32_t i = first;
    while (i < nord) {
        int64_t off = rd32(f->items + 12ull * s->ord[i] + 4);
        if (!bsearch(&off, sorted, (size_t)ns, sizeof *sorted, i64_cmp)) break;
        i++;
    }
    free(sorted);
    m->end = i < nord ? rd32(f->items + 12ull * s->ord[i] + 4) : f->data_n;
    m->first = first;
    m->last = i;
    int fits = m->end <= f->data_n && m->end - mo <= MESH_MAX && !field_in(f, mo, m->end);
    for (int q = 0; q < ns && fits; q++) fits = st[q] >= (int64_t)mo && in(m->end, st[q], len[q]);
    int64_t top = st[2];
    free(st);
    free(len);
    if (!fits) return m;
    const uint8_t *root = d + top + CNODE;   // node 1 of the top tree: lanes lx hx ly hy lz hz, 4 floats each
    for (int a = 0; a < 3; a++) {
        m->lo[a] = INFINITY;
        m->hi[a] = -INFINITY;
        for (int l = 0; l < 4; l++) {
            double lo = rdf(root + 32 * a + 4 * l), hi = rdf(root + 32 * a + 16 + 4 * l);
            if (lo < 1e30 && lo < m->lo[a]) m->lo[a] = lo;
            if (hi > -1e30 && hi > m->hi[a]) m->hi[a] = hi;
        }
        if (!(m->lo[a] <= m->hi[a]) || !isfinite(m->lo[a]) || !isfinite(m->hi[a])) return m;
    }
    m->keybits = d[mo + 28];
    m->ok = 1;
    return m;
}

// v turned by unit quaternion q (x, y, z, w): v + w t + q x t, t = 2 q x v
static void qturn(const double q[4], const double v[3], double o[3]) {
    double tx = 2 * (q[1] * v[2] - q[2] * v[1]), ty = 2 * (q[2] * v[0] - q[0] * v[2]), tz = 2 * (q[0] * v[1] - q[1] * v[0]);
    o[0] = v[0] + q[3] * tx + (q[1] * tz - q[2] * ty);
    o[1] = v[1] + q[3] * ty + (q[2] * tx - q[0] * tz);
    o[2] = v[2] + q[3] * tz + (q[0] * ty - q[1] * tx);
}

// The box of mesh m placed by rotation q, scale sc and translation tr.
static void placed_box(const Mesh *m, const double q[4], const double sc[3], const double tr[3], double lo[3],
                       double hi[3]) {
    for (int a = 0; a < 3; a++) lo[a] = INFINITY, hi[a] = -INFINITY;
    for (int c = 0; c < 8; c++) {
        double v[3], o[3];
        for (int a = 0; a < 3; a++) v[a] = ((c >> a) & 1 ? m->hi[a] : m->lo[a]) * sc[a];
        qturn(q, v, o);
        for (int a = 0; a < 3; a++) {
            double x = o[a] + tr[a];
            if (x < lo[a]) lo[a] = x;
            if (x > hi[a]) hi[a] = x;
        }
    }
}

static double dist3(const double a[3], const float b[3]) {
    double s = 0;
    for (int i = 0; i < 3; i++) {
        double d = a[i] - b[i];
        s += d * d;
    }
    return sqrt(s);
}

// Whether a collision instance whose box centers at c with half-diagonal h is the copied instance's (sphere mine)
// rather than another prop's at the same spot: the sphere it fits best wins (the least center distance plus radius
// difference); mine on a tie.
static int is_mine(const double c[3], double h, const MapColiPlace *p) {
    double best = dist3(c, p->sphere) + fabs(h - p->sphere[3]);
    int mine = 1;
    for (int j = 0; j < p->nothers; j++) {
        const float *o = p->others + 4 * j;
        double e = dist3(c, o) + fabs(h - o[3]);
        if (e < best) best = e, mine = 0;
    }
    return mine;
}

// ---- the compound's bounding tree
typedef struct {
    int leaf, nk, depth;
    uint32_t kids[4], parent, leaves;
    double lo[4][3], hi[4][3];
} Node;
typedef struct { Node *n; uint32_t count; const double *box; } Tree;   // box: per instance lo xyz, hi xyz

static void span(const Tree *t, uint32_t a, uint32_t b, double lo[3], double hi[3]) {
    for (int q = 0; q < 3; q++) lo[q] = INFINITY, hi[q] = -INFINITY;
    for (uint32_t i = a; i < b; i++)
        for (int q = 0; q < 3; q++) {
            if (t->box[6 * i + q] < lo[q]) lo[q] = t->box[6 * i + q];
            if (t->box[6 * i + 3 + q] > hi[q]) hi[q] = t->box[6 * i + 3 + q];
        }
}

static uint32_t make(Tree *t, uint32_t a, uint32_t b, uint32_t parent) {   // instances [a, b); its node's number
    uint32_t me = t->count++;
    Node *n = &t->n[me];
    memset(n, 0, sizeof *n);
    n->parent = parent;
    n->leaves = b - a;
    if (b - a <= 4) {
        n->leaf = 1;
        n->depth = 1;
        for (uint32_t i = a; i < b; i++) {
            n->kids[n->nk] = i;
            for (int q = 0; q < 3; q++) n->lo[n->nk][q] = t->box[6 * i + q], n->hi[n->nk][q] = t->box[6 * i + 3 + q];
            n->nk++;
        }
        return me;
    }
    uint32_t len = b - a, depth = 0;
    for (int g = 0; g < 4; g++) {
        uint32_t ga = a + g * len / 4, gb = a + (g + 1) * len / 4;
        uint32_t c = make(t, ga, gb, me);
        n = &t->n[me];
        n->kids[g] = c;
        if ((uint32_t)t->n[c].depth > depth) depth = (uint32_t)t->n[c].depth;
        span(t, ga, gb, n->lo[g], n->hi[g]);
    }
    n->nk = 4;
    n->depth = (int)depth + 1;
    return me;
}

static void node_bytes(const Node *n, uint8_t *o) {   // n NULL: node 0, the empty one before the root
    memset(o, 0, CNODE);
    for (int a = 0; a < 3; a++)
        for (int l = 0; l < 4; l++) {
            int has = n && l < n->nk;
            wrf(o + 32 * a + 4 * l, has ? (float)n->lo[l][a] : FMAX);
            wrf(o + 32 * a + 16 + 4 * l, has ? (float)n->hi[l][a] : -FMAX);
        }
    if (!n) return;
    for (int l = 0; l < 4; l++) wr32(o + 96 + 4 * l, l < n->nk ? n->kids[l] : n->leaf ? 0xffffffffu : 0);
    o[116] = (uint8_t)n->leaf;
    o[117] = (uint8_t)n->depth;
    wr32(o + 120, n->parent);
    wr32(o + 124, n->leaves);
}

// The mesh instance i of source s's body sb points at.
static Mesh *mesh_of(Src *s, const Types *t, const SrcBody *sb, uint32_t i) {
    uint64_t at = sb->ia + (uint64_t)INST * i + 48;
    int64_t mo = (int64_t)((uint64_t)at + rd64(s->f->data + at));
    return mo < 0 ? NULL : mesh_at(s, t, (uint64_t)mo);
}

// ---- building
typedef struct {
    int src;
    uint32_t group, prop, scale_bits, body;
    int64_t item;   // the compound's item among the new ones; -1: no instance matched
} Built;

int map_place_coli(const MapColiFile *srcf, int nsrc, const MapColiFile *dst, const MapColiPlace *pl, int np,
                   uint16_t *bodies, int *meshes, int *compounds, uint8_t **out, size_t *out_n, char *why,
                   size_t why_cap) {
    int ret = 0;
#define FAIL(...)                              \
    do {                                       \
        snprintf(why, why_cap, __VA_ARGS__);   \
        goto done;                             \
    } while (0)
#define NOMEM()                                  \
    do {                                         \
        snprintf(why, why_cap, "out of memory"); \
        ret = -1;                                \
        goto done;                               \
    } while (0)
    Types t = {0};
    Src *src = calloc(nsrc ? (size_t)nsrc : 1, sizeof *src);
    Buf recs = {0}, items = {0}, ptrs = {0}, tail = {0}, ob = {0};
    Built *built = NULL;
    int nbuilt = 0, built_cap = 0;
    uint32_t *match = NULL;
    double *box = NULL;
    float *ts = NULL;   // per matched instance: its translation and scale in the prop's space, as stored
    Node *nodes = NULL;
    uint32_t nitems = 0, count = 0;
    *out = NULL;
    *out_n = 0;
    *meshes = *compounds = 0;
    if (!src) NOMEM();
    for (int k = 0; k < np; k++) bodies[k] = 0;
    int r = types_read(dst, &t);
    if (r < 0) NOMEM();
    if (!r) FAIL("mapcoli/%s: a type table this build doesn't read", MAP_COLI_TARGET);
    uint32_t dkb, dcnt;
    uint64_t dboff;
    int64_t des;
    if (!body_array(dst, &t, &dkb, &dboff, &dcnt, &des) || des != BODY || !dcnt)
        FAIL("mapcoli/%s: no body array of %d-byte records", MAP_COLI_TARGET, BODY);
    uint32_t shape_pt = field_type(dst, dboff), name_pt = 0;
    for (uint32_t b = 0; b < dcnt && !name_pt; b++) name_pt = field_type(dst, dboff + (uint64_t)BODY * b + 24);
    if (!shape_pt) FAIL("mapcoli/%s: its bodies' shape field isn't a listed pointer", MAP_COLI_TARGET);
    for (int i = 0; i < nsrc; i++) src[i].f = &srcf[i];
    match = malloc(sizeof *match * MAP_COLI_MAX_INSTANCES);
    box = malloc(sizeof *box * 6 * MAP_COLI_MAX_INSTANCES);
    ts = malloc(sizeof *ts * 6 * MAP_COLI_MAX_INSTANCES);
    nodes = malloc(sizeof *nodes * (2 * MAP_COLI_MAX_INSTANCES + 2));
    if (!match || !box || !ts || !nodes) NOMEM();
    for (int k = 0; k < np; k++) {
        const MapColiPlace *p = &pl[k];
        if (p->src < 0 || p->src >= nsrc) FAIL("a placement names no collision file");
        Src *s = &src[p->src];
        if (!s->state) {
            char w[160] = "";
            if (s->f->type_n != dst->type_n || memcmp(s->f->type, dst->type, (size_t)dst->type_n))
                FAIL("a source collision file's type table differs from mapcoli/%s's", MAP_COLI_TARGET);
            int rr = src_read(s, &t, w, sizeof w);
            if (rr < 0) NOMEM();
            if (!rr) FAIL("a source collision file: %s", w);
            s->state = 1;
        }
        uint32_t sbits;
        memcpy(&sbits, &p->scale, 4);
        double K = p->scale;
        const uint8_t *d = s->f->data;
        for (uint32_t b = 0; b < s->nbody; b++) {
            const SrcBody *sb = &s->body[b];
            if (!sb->ok) continue;
            Built *bt = NULL;
            for (int i = 0; i < nbuilt && !bt; i++)
                if (built[i].src == p->src && built[i].group == p->group && built[i].prop == p->prop &&
                    built[i].scale_bits == sbits && built[i].body == b)
                    bt = &built[i];
            if (!bt) {   // this prop's instances in body b, built into a compound
                uint32_t n = 0;
                for (uint32_t i = 0; i < sb->cnt; i++) {
                    const uint8_t *e = d + sb->ia + (uint64_t)INST * i;
                    double tr[3], d2 = 0;
                    for (int q = 0; q < 3; q++) {
                        tr[q] = rdf(e + 16 + 4 * q);
                        double dd = tr[q] - p->from[q];
                        d2 += dd * dd;
                    }
                    if (!(d2 <= MAP_PLACE_SAME_SPOT * MAP_PLACE_SAME_SPOT)) continue;
                    int fine = 1;   // rotation, translation and scale: finite and in range, or the instance is skipped
                    for (int q = 0; q < 10 && fine; q++) {   // +0 rotation, +16 translation, +32 scale
                        double v = rdf(e + 4 * q + (q >= 7 ? 4 : 0));
                        fine = isfinite(v) && fabs(v) <= MAP_COLI_SRC_LIMIT;
                    }
                    if (!fine) continue;
                    Mesh *m = mesh_of(s, &t, sb, i);
                    if (!m) {
                        int64_t mo = (int64_t)(sb->ia + (uint64_t)INST * i + 48 + rd64(e + 48));
                        if (mo < 0) continue;
                        NOMEM();
                    }
                    if (!m->ok) continue;
                    double q4[4], sc[3], lo[3], hi[3], c[3], h2 = 0;
                    for (int q = 0; q < 4; q++) q4[q] = rdf(e + 4 * q);
                    for (int q = 0; q < 3; q++) sc[q] = rdf(e + 32 + 4 * q);
                    placed_box(m, q4, sc, tr, lo, hi);
                    for (int q = 0; q < 3; q++) c[q] = (lo[q] + hi[q]) / 2, h2 += (hi[q] - lo[q]) * (hi[q] - lo[q]);
                    if (!is_mine(c, sqrt(h2) / 2, p)) continue;
                    if (n == MAP_COLI_MAX_INSTANCES)
                        FAIL("prop %u: more than %d collision instances", p->prop, MAP_COLI_MAX_INSTANCES);
                    match[n++] = i;
                }
                if (nbuilt == built_cap) {
                    int c = built_cap ? 2 * built_cap : 32;
                    Built *q = realloc(built, sizeof *q * (size_t)c);
                    if (!q) NOMEM();
                    built = q;
                    built_cap = c;
                }
                bt = &built[nbuilt++];
                *bt = (Built){p->src, p->group, p->prop, sbits, b, -1};
                if (!n) continue;
                // the meshes, each copied once (same offset modulo 64 as in the source); the instances' boxes
                uint64_t keys = 0;
                for (uint32_t j = 0; j < n; j++) {
                    const uint8_t *e = d + sb->ia + (uint64_t)INST * match[j];
                    Mesh *m = mesh_of(s, &t, sb, match[j]);   // (read above: found, no allocation)
                    if (m->tail_at < 0) {
                        size_t pad = (size_t)((m->mo + 64 - tail.n % 64) % 64), at;
                        if (!put(&tail, NULL, pad, 1, NULL) || !put(&tail, d + m->mo, (size_t)(m->end - m->mo), 1, &at))
                            NOMEM();
                        m->tail_at = (int64_t)at;
                        for (uint32_t q = m->first; q < m->last; q++) {
                            const uint8_t *it = s->f->items + 12ull * s->ord[q];
                            if (!put4(&items, rd32(it), 1, (uint32_t)(at + (rd32(it + 4) - m->mo)), rd32(it + 8))) NOMEM();
                            nitems++;
                        }
                        ++*meshes;
                        if (tail.n > MAP_COLI_MAX_TAIL)
                            FAIL("the placed models' collision passes %u MB", MAP_COLI_MAX_TAIL >> 20);
                    }
                    keys += 1ull << m->keybits;
                    double q4[4], s2[3], t2[3];
                    float *tj = ts + 6 * j;
                    for (int q = 0; q < 4; q++) q4[q] = rdf(e + 4 * q);
                    for (int q = 0; q < 3; q++) {
                        tj[q] = (float)(K * ((double)rdf(e + 16 + 4 * q) - p->from[q]));
                        tj[3 + q] = (float)(K * rdf(e + 32 + 4 * q));
                        t2[q] = tj[q], s2[q] = tj[3 + q];
                    }
                    placed_box(m, q4, s2, t2, box + 6 * j, box + 6 * j + 3);
                    for (int q = 0; q < 6; q++)   // (stored as floats below)
                        if (!(fabs(box[6 * j + q]) <= MAP_COLI_SRC_LIMIT))
                            FAIL("prop %u: its collision holds numbers this build doesn't read", p->prop);
                }
                if (keys > 0x7fffffffu) FAIL("prop %u: its collision has too many shape keys", p->prop);
                size_t co, ia, da, na;
                if (!put(&tail, NULL, COMPOUND, 64, &co) || !put(&tail, NULL, (size_t)INST * n, 1, &ia)) NOMEM();
                double L[3] = {INFINITY, INFINITY, INFINITY}, H[3] = {-INFINITY, -INFINITY, -INFINITY};
                for (uint32_t j = 0; j < n; j++) {
                    const uint8_t *e = d + sb->ia + (uint64_t)INST * match[j];
                    uint8_t *w = tail.d + ia + (size_t)INST * j;
                    Mesh *m = mesh_of(s, &t, sb, match[j]);
                    const float *t2 = ts + 6 * j, *s2 = ts + 6 * j + 3;
                    uint8_t fl = e[28] | 0x60;
                    for (int q = 0; q < 3; q++) {
                        if (fabs((double)t2[q]) > 1e-6) fl |= 0x02;
                        if (fabs((double)s2[q] - 1.0) > 1e-5) fl |= 0x08;
                    }
                    if (fabs((double)rdf(e + 12)) < 0.99999) fl |= 0x04;
                    memcpy(w, e, 16);                          // rotation
                    for (int q = 0; q < 3; q++) wrf(w + 16 + 4 * q, t2[q]);
                    w[28] = fl;
                    for (int q = 0; q < 3; q++) wrf(w + 32 + 4 * q, s2[q]);
                    memcpy(w + 44, e + 44, 4);                 // shape tag, and the u16 after it
                    wr64(w + 48, (uint64_t)((int64_t)m->tail_at - (int64_t)(ia + (size_t)INST * j + 48)));
                    memcpy(w + 56, e + 56, 8);                 // user data
                    for (int q = 0; q < 3; q++) {
                        if (box[6 * j + q] < L[q]) L[q] = box[6 * j + q];
                        if (box[6 * j + 3 + q] > H[q]) H[q] = box[6 * j + 3 + q];
                    }
                }
                Tree tr = {nodes, 1, box};
                make(&tr, 0, n, 0);
                if (!put(&tail, NULL, CDATA, 16, &da) || !put(&tail, NULL, (size_t)CNODE * tr.count, 64, &na)) NOMEM();
                node_bytes(NULL, tail.d + na);
                for (uint32_t j = 1; j < tr.count; j++) node_bytes(&nodes[j], tail.d + na + (size_t)CNODE * j);
                uint8_t *dd = tail.d + da;
                wr64(dd + 56, (uint64_t)((int64_t)na - (int64_t)(da + 56)));
                wr32(dd + 64, tr.count);
                wr32(dd + 72, 0);   // first free node
                dd[76] = 1;         // compact
                dd[80] = 2;         // tree type
                dd[81] = 1;         // SAH
                uint8_t *c = tail.d + co;
                c[24] = 9;          // compound
                c[25] = 2;          // composite dispatch
                wr16(c + 26, 4);
                uint8_t kb = 0;
                while (kb < 32 && (n >> kb)) kb++;
                c[28] = kb;         // bit length of the instance count
                wr32(c + 64, 0xffffffffu);
                wr64(c + 72, (uint64_t)((int64_t)ia - (int64_t)(co + 72)));
                wr32(c + 80, n);
                wr32(c + 84, 0);
                wr32(c + 88, 0xffffffffu);
                wr32(c + 92, n);
                double dg = 0;
                for (int q = 0; q < 3; q++) {
                    wrf(c + 112 + 4 * q, (float)L[q]);
                    wrf(c + 128 + 4 * q, (float)H[q]);
                    dg += (H[q] - L[q]) * (H[q] - L[q]);
                }
                wrf(c + 144, (float)(sqrt(dg) / 2));
                c[148] = 1;         // mutable
                wr32(c + 152, (uint32_t)keys);
                wr64(c + 176, (uint64_t)((int64_t)da - (int64_t)(co + 176)));
                bt->item = nitems;
                if (!put4(&items, sb->w_compound, 1, (uint32_t)co, 1) || !put4(&items, sb->w_inst, 1, (uint32_t)ia, n) ||
                    !put4(&items, sb->w_data, 1, (uint32_t)da, 1) || !put4(&items, sb->w_nodes, 1, (uint32_t)na, tr.count))
                    NOMEM();
                nitems += 4;
                ++*compounds;
                if (tail.n > MAP_COLI_MAX_TAIL) FAIL("the placed models' collision passes %u MB", MAP_COLI_MAX_TAIL >> 20);
            }
            if (bt->item < 0) continue;
            if (count == MAP_COLI_MAX_BODIES) FAIL("more than %d collision bodies", MAP_COLI_MAX_BODIES);
            // the body: the compound at the copy's spot, turned by its yaw
            size_t at;
            if (!put(&recs, NULL, BODY, 1, &at)) NOMEM();
            uint8_t *rec = recs.d + at;
            double a = (double)p->yaw * 3.14159265358979323846 / 180.0;
            wr32(rec + 16, sb->filter);
            for (int q = 0; q < 3; q++) wrf(rec + 48 + 4 * q, p->at[q]);
            wrf(rec + 68, (float)sin(a / 2));
            wrf(rec + 76, (float)cos(a / 2));
            wrf(rec + 112, -1.0f);
            wr16(rec + 136, 0xffff);
            wrf(rec + 140, 1.0f);
            wr32(rec + 144, 0x00ffffffu);
            wr32(rec + 148, 0x7fffffffu);
            wr32(rec + 172, 0xffffffffu);
            if (!put4(&ptrs, shape_pt, 0, (uint32_t)at, 0x80000000u | (uint32_t)bt->item)) NOMEM();
            uint32_t nm = 0;
            for (uint32_t db = 0; db < dcnt && sb->name && name_pt && !nm; db++) {
                size_t ln;
                const char *dn = body_name(dst, dboff + (uint64_t)BODY * db, &ln);
                if (dn && field_type(dst, dboff + (uint64_t)BODY * db + 24) == name_pt && ln == sb->name_len &&
                    !memcmp(dn, sb->name, ln))
                    nm = (uint32_t)(rd64(dst->data + dboff + (uint64_t)BODY * db + 24) & 0xffffffffu);
            }
            if (nm && !put4(&ptrs, name_pt, 0, (uint32_t)at + 24, nm)) NOMEM();
            count++;
            bodies[k]++;
        }
    }
    if (count) {
        uint8_t head[36];
        memcpy(head, "XCXB", 4);
        wr32(head + 4, 2);
        wr32(head + 8, dkb);
        wr32(head + 12, BODY);
        wr32(head + 16, count);
        wr32(head + 20, nitems);
        wr32(head + 24, (uint32_t)(ptrs.n / 16));
        wr32(head + 28, (uint32_t)tail.n);
        wr32(head + 32, 0);
        if (!put(&ob, head, 36, 1, NULL) || !put(&ob, recs.d, recs.n, 1, NULL) || !put(&ob, items.d, items.n, 1, NULL) ||
            !put(&ob, ptrs.d, ptrs.n, 1, NULL) || !put(&ob, tail.d, tail.n, 1, NULL))
            NOMEM();
        *out = ob.d;
        *out_n = ob.n;
        ob.d = NULL;
    }
    ret = 1;
done:
    types_free(&t);
    for (int i = 0; src && i < nsrc; i++) src_free(&src[i]);
    free(src);
    free(recs.d);
    free(items.d);
    free(ptrs.d);
    free(tail.d);
    free(ob.d);
    free(built);
    free(match);
    free(box);
    free(ts);
    free(nodes);
    return ret;
#undef FAIL
#undef NOMEM
}
