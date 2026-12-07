// creator_layout_edit (runtime/creator_layout.c) on made-up layouts: files with the LAGP 10003 header and random
// contents, sizes and section offsets, the offsets often pointing back into the file so the readers walk it. Every one
// must be refused (none is the creator's layout), without reading or writing outside the buffer: on Linux the test
// builds this with AddressSanitizer. No game files. Built and run by tests/creator_layout_test.py.
#include <stdarg.h>
#include "../runtime/creator_layout.c"

// the serving half is not used here
uint8_t *bdat_merge_game_file(const char *mount, const char *key, size_t *n, char *why, size_t cap) {
    (void)mount; (void)key; (void)n; (void)why; (void)cap;
    return NULL;
}
int avatar_hair_layout_wanted(void) { return 0; }
const char *romfs_mount_name(void) { return ""; }
void rt_log(const char *fmt, ...) { (void)fmt; }
const RtConfig *rt_config(void) { return NULL; }
void sha256_init(Sha256 *s) { (void)s; }
void sha256_update(Sha256 *s, const void *data, size_t n) { (void)s; (void)data; (void)n; }
void sha256_final(Sha256 *s, uint8_t out[32]) { (void)s; (void)out; }
void plat_file_mkdir_p(const char *path) { (void)path; }
int plat_file_write_atomic(const char *path, const void *data, size_t n) { (void)path; (void)data; (void)n; return 0; }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }

static uint64_t seed = 0x9e3779b97f4a7c15ull;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (uint32_t)seed; }

int main(void) {
    int made = 0, runs = 20000;
    for (int i = 0; i < runs; i++) {
        size_t n = 64 + rnd() % 4096;
        uint8_t *d = malloc(n);   // exactly n bytes, so a read past the end is caught
        for (size_t k = 0; k < n; k++) d[k] = (uint8_t)rnd();
        memcpy(d, "LAGP", 4);
        uint32_t v = 10003;
        memcpy(d + 4, &v, 4);
        // small numbers and offsets inside the file, so the section and table readers get somewhere
        for (size_t k = 8; k + 4 <= n; k += 4) {
            uint32_t r = rnd() % 4, w;
            if (r == 0) w = rnd() % 16;
            else if (r == 1) w = rnd() % (uint32_t)n;
            else continue;
            memcpy(d + k, &w, 4);
        }
        size_t on = 0;
        const char *why;
        uint8_t *o = creator_layout_edit(d, n, &on, &why);
        if (o) { made++; free(o); }
        free(d);
    }
    // the edge cases: too short, wrong magic, wrong version
    uint8_t small[64] = "LAGP";
    size_t on;
    const char *why;
    int refused = !creator_layout_edit(small, 8, &on, &why) && !creator_layout_edit(small, 64, &on, &why);
    memcpy(small, "XXXX", 4);
    refused = refused && !creator_layout_edit(small, 64, &on, &why);
    printf("%d made-up layouts, %d edited; edge cases %s\n", runs, made, refused ? "refused" : "NOT refused");
    return made || !refused;
}
