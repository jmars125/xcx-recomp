// Driver for tests/map_place_test.py: runs runtime/map_place.c map_place_group on a chunk file with placements from a
// text file (one per line: prop x y z yaw scale base) and writes the result, or prints the reason it was refused.
//   map_place_check <chunk> <places.txt> <out>   -> "OK <bytes> <lo xyz> <hi xyz> <left code per placement>" or
//   "REFUSED <why>"
#include <stdio.h>
#include <stdlib.h>

#include "map_place.h"

int main(int argc, char **argv) {
    if (argc != 4) return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc(n ? (size_t)n : 1);
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) return 2;
    fclose(f);
    static MapPlace p[4096];
    static unsigned char left[4096];
    int np = 0;
    FILE *q = fopen(argv[2], "r");
    if (!q) return 2;
    unsigned prop, base;
    float x, y, z, yaw, s;
    while (np < 4096 && fscanf(q, "%u %f %f %f %f %f %u", &prop, &x, &y, &z, &yaw, &s, &base) == 7)
        p[np++] = (MapPlace){prop, {x, y, z}, yaw, s, (unsigned char)base};
    fclose(q);
    unsigned char *o;
    size_t on;
    float lo[3], hi[3];
    char why[256];
    if (map_place_group(b, (size_t)n, p, np, left, &o, &on, lo, hi, why, sizeof why) != 1) {
        printf("REFUSED %s\n", why);
        return 0;
    }
    f = fopen(argv[3], "wb");
    if (!f) return 2;
    fwrite(o, 1, on, f);
    fclose(f);
    printf("OK %zu %.9g %.9g %.9g %.9g %.9g %.9g", on, lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
    for (int k = 0; k < np; k++) printf(" %u", left[k]);
    printf("\n");
    free(o);
    free(b);
    return 0;
}
