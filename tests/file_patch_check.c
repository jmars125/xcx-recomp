// runtime/file_patch.c's applier on files: file_patch_check SRC PATCH OUT. Prints "ok <size>" and writes OUT, or
// "refused <reason>" (exit 1). For tests/file_patch_test.py.
#define FILE_PATCH_NO_SERVE
#include "../runtime/file_patch.c"

static uint8_t *slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = malloc(sz > 0 ? (size_t)sz : 1);
    *n = p && sz >= 0 && fread(p, 1, (size_t)sz, f) == (size_t)sz ? (size_t)sz : 0;
    fclose(f);
    return p;
}

int main(int argc, char **argv) {
    if (argc != 4) return 2;
    size_t sn = 0, pn = 0, on = 0;
    uint8_t *src = slurp(argv[1], &sn), *patch = slurp(argv[2], &pn);
    if (!src || !patch) return 2;
    char why[200];
    uint8_t *out = file_patch_apply(patch, pn, src, sn, &on, why, sizeof why);
    if (!out) {
        printf("refused %s\n", why);
        return 1;
    }
    FILE *f = fopen(argv[3], "wb");
    if (!f || fwrite(out, 1, on, f) != on) return 2;
    fclose(f);
    printf("ok %zu\n", on);
    return 0;
}
