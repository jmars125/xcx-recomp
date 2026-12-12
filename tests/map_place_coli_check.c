// Driver for tests/map_place_coli_test.py: runs runtime/map_place_coli.c map_place_coli on collision files and
// placements from a text file and writes the bodies file, or prints the reason it was refused.
//   map_place_coli_check <places.txt> <out> <target.wihkar> <source.wihkar>...
// places.txt, one placement a line: src group prop at.x at.y at.z yaw scale from.x from.y from.z sphere.x sphere.y
// sphere.z sphere.r n, then n spheres of 4 numbers.
//   -> "OK <bytes> <meshes> <compounds> <bodies per placement>" or "REFUSED <why>"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "map_place_coli.h"

static unsigned char *slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc(len ? (size_t)len : 1);
    if (b && fread(b, 1, (size_t)len, f) != (size_t)len) b = NULL;
    fclose(f);
    *n = (size_t)len;
    return b;
}
static uint32_t rd32(const unsigned char *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint32_t be32(const unsigned char *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static int cmp64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

// A collision file's parts, as runtime/map_overlay.c coli_view finds them (no checks: the test's files are good).
static int view(const unsigned char *b, MapColiFile *f) {
    uint32_t t = rd32(b + 160), o = t + 8;
    o += be32(b + o) & 0x3fffffff;                      // SDKV
    uint32_t ds = be32(b + o) & 0x3fffffff;             // DATA
    f->data = b + o + 8;
    f->data_n = ds - 8;
    o += ds;
    f->type = b + o;
    f->type_n = be32(b + o) & 0x3fffffff;
    o += (uint32_t)f->type_n;
    o += 8;                                             // INDX
    uint32_t is = be32(b + o) & 0x3fffffff;             // ITEM
    f->items = b + o + 8;
    f->nitems = (is - 8) / 12;
    o += is;
    uint32_t ps = be32(b + o) & 0x3fffffff;             // PTCH
    const unsigned char *pt = b + o + 8;
    uint64_t n = 0;
    for (uint32_t p = 0; p + 8 <= ps - 8; p += 8 + 4 * rd32(pt + p + 4)) n += rd32(pt + p + 4);
    uint64_t *fl = malloc(8 * (n ? n : 1));
    n = 0;
    for (uint32_t p = 0; p + 8 <= ps - 8; p += 8 + 4 * rd32(pt + p + 4))
        for (uint32_t j = 0; j < rd32(pt + p + 4); j++) fl[n++] = (uint64_t)rd32(pt + p + 8 + 4 * j) << 32 | rd32(pt + p);
    qsort(fl, n, 8, cmp64);
    f->fields = fl;
    f->nfields = n;
    return 1;
}

int main(int argc, char **argv) {
    if (argc < 5) return 2;
    size_t n;
    MapColiFile dst, src[8];
    int nsrc = argc - 4;
    unsigned char *db = slurp(argv[3], &n);
    if (!db || nsrc > 8) return 2;
    view(db, &dst);
    for (int i = 0; i < nsrc; i++) {
        unsigned char *sb = slurp(argv[4 + i], &n);
        if (!sb) return 2;
        view(sb, &src[i]);
    }
    static MapColiPlace p[4096];
    static uint16_t bodies[4096];
    int np = 0;
    FILE *q = fopen(argv[1], "r");
    if (!q) return 2;
    int s, no;
    unsigned g, pr;
    float v[13];
    while (np < 4096 && fscanf(q, "%d %u %u %f %f %f %f %f %f %f %f %f %f %f %f %d", &s, &g, &pr, &v[0], &v[1], &v[2],
                               &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9], &v[10], &v[11], &no) == 16) {
        float *o = malloc(sizeof *o * 4 * (size_t)(no ? no : 1));
        for (int j = 0; j < 4 * no; j++)
            if (fscanf(q, "%f", &o[j]) != 1) return 2;
        p[np++] = (MapColiPlace){s, g, pr, {v[0], v[1], v[2]}, v[3], v[4], {v[5], v[6], v[7]}, {v[8], v[9], v[10], v[11]},
                                 o, no};
    }
    fclose(q);
    unsigned char *out;
    size_t out_n;
    int meshes, compounds;
    char why[256];
    int r = map_place_coli(src, nsrc, &dst, p, np, bodies, &meshes, &compounds, &out, &out_n, why, sizeof why);
    if (r != 1) {
        printf("REFUSED %s\n", why);
        return 0;
    }
    FILE *f = fopen(argv[2], "wb");
    if (!f) return 2;
    if (out_n) fwrite(out, 1, out_n, f);
    fclose(f);
    printf("OK %zu %d %d", out_n, meshes, compounds);
    for (int k = 0; k < np; k++) printf(" %u", bodies[k]);
    printf("\n");
    free(out);
    return 0;
}
