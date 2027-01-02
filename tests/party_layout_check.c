// party_layout_edit (runtime/party_layout.c) on made-up layouts, no game files:
//   - a small one with all the edit looks for (build below) gets its tenth row;
//   - the same one cut short at every length and with every word of it changed never leads outside its buffer;
//   - files with the LAGP 10003 header and random contents, sizes and section offsets, the offsets often pointing back
//     into the file, are refused.
// Every buffer has exactly the file's size, and on Linux the test builds this with AddressSanitizer. Built and run by
// tests/party_layout_test.py.
#include <stdarg.h>
#include "../runtime/party_layout.c"

// the serving half is not used here
uint8_t *rom_archive_find(const char *key, size_t *n, int *lasting) {
    (void)key; (void)n; (void)lasting;
    return NULL;
}
int romfs_mod_file(const char *path, char *out, size_t cap) { (void)path; (void)out; (void)cap; return 0; }
void romfs_mods_claim_also(int (*claims)(const char *key)) { (void)claims; }
void rt_log(const char *fmt, ...) { (void)fmt; }
const RtConfig *rt_config(void) { return NULL; }
void plat_file_mkdir_p(const char *path) { (void)path; }
uint8_t *plat_file_read(const char *path, uint64_t *size) { (void)path; (void)size; return NULL; }
int plat_file_write_atomic(const char *path, const void *data, size_t n) { (void)path; (void)data; (void)n; return 0; }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }

static uint64_t seed = 0x9e3779b97f4a7c15ull;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (uint32_t)seed; }

// ---- a layout of the main menu's shape: the same sections, symbols, tracks and labels, none of its content

enum { S_TOP = 1, S_LIST, S_ROW, S_LINE = S_ROW + KIDS, S_PICTURE, SYMBOLS = S_PICTURE + 4 };   // in the order the tree is walked

static Lay B_;
static uint32_t put(const void *src, size_t len) { return (uint32_t)app(&B_, src, len); }
#define PUT(...) put((const uint32_t[]){__VA_ARGS__}, sizeof((const uint32_t[]){__VA_ARGS__}))

static uint8_t *build(size_t *n) {
    memset(&B_, 0, sizeof B_);
    put(NULL, 0x40);
    memcpy(B_.d, "LAGP", 4);
    w32(&B_, 4, 10003);

    // tracks: the nine rows', then the line's four pictures'
    const uint32_t b = PUT(0, 0, KIDS + 4);
    w32(&B_, 0x18, b);
    uint8_t tracks[(KIDS + 4) * 0x40] = {0};
    for (int i = 0; i < KIDS + 4; i++) {
        uint32_t t[16] = {0};
        if (i < KIDS) {
            const float at[2] = {0.5f, 0.3f + PITCH * (float)(KIDS - 1 - i)};   // 09 is the first and the lowest
            t[0] = 1, t[2] = put(at, sizeof at) - b;
        } else {
            static const uint32_t last[4] = {25, 30, 35, 45};
            const float at[2] = {0.4f, 0.3f};
            t[0] = 2;
            t[1] = PUT(0, last[i - KIDS]) - b;
            t[2] = put(at, sizeof at) - b;
            t[3] = PUT(0xffffffff, 0x00ffffff) - b;
            t[6] = put("\0\0", 2) - b, t[7] = put("\0\1", 2) - b, t[8] = put("\0\0", 2) - b;
            t[10] = 0x70500, t[12] = 3, t[13] = last[i - KIDS], t[14] = END, t[15] = END;
        }
        memcpy(tracks + 0x40 * i, t, 0x40);
    }
    w32(&B_, b + 4, put(tracks, sizeof tracks) - b);

    // symbols
    const uint32_t B = PUT(0, SYMBOLS, 0, 0);
    w32(&B_, 0x3c, B);
    static const struct { int parent; const char *name; } sym[SYMBOLS] = {
        {-1, "top"}, {0, "mc_Top"}, {S_TOP, "mc_SubMenuTitle"},
        {S_LIST, "mc_SubMenuTitle09"}, {S_LIST, "mc_SubMenuTitle08"}, {S_LIST, "mc_SubMenuTitle07"}, {S_LIST, "mc_SubMenuTitle06"},
        {S_LIST, "mc_SubMenuTitle05"}, {S_LIST, "mc_SubMenuTitle04"}, {S_LIST, "mc_SubMenuTitle03"}, {S_LIST, "mc_SubMenuTitle02"},
        {S_LIST, "mc_SubMenuTitle01"}, {S_TOP, "mc_FrameSub"},
        {S_LINE, "five"}, {S_LINE, "six"}, {S_LINE, "seven"}, {S_LINE, "nine"}};
    uint32_t recs[SYMBOLS][7] = {{0}}, inst[SYMBOLS][8] = {{1, 0, SYMBOLS - 1}};
    uint16_t nums[SYMBOLS] = {1};
    uint32_t used = 1;
    for (int i = 0; i < SYMBOLS; i++) {
        uint32_t kid[16], n_kid = 0, c;
        for (int k = 0; k < SYMBOLS; k++) if (sym[k].parent == i) kid[n_kid++] = (uint32_t)k;
        recs[i][6] = put(sym[i].name, strlen(sym[i].name) + 1) - B;
        recs[i][1] = (c = PUT(8, n_kid)) - B;
        for (uint32_t k = 0; k < n_kid; k++) PUT(1, (i == S_LIST ? k : i == S_LINE ? KIDS + k : 0) << 16 | 0xffff);
        if (n_kid) {   // the display list: an entry a child, then the slots that are symbols
            uint16_t e[16][6] = {{0}}, slot[16];
            for (uint32_t k = 0; k < n_kid; k++) e[k][2] = e[k][4] = slot[k] = (uint16_t)k, e[k][3] = (uint16_t)kid[k];
            recs[i][3] = (c = PUT(n_kid, 16, n_kid, 0)) - B;
            put(e, 12 * n_kid);
            w32(&B_, c + 12, put(slot, 2 * n_kid) - c);
        }
        if (i) {
            inst[i][0] = n_kid, inst[i][1] = used, inst[i][3] = (uint32_t)sym[i].parent;
            for (uint32_t k = 0; k < n_kid; k++) nums[used++] = (uint16_t)kid[k];
        }
    }
    inst[S_TOP][2] = SYMBOLS - 2, inst[S_LIST][2] = KIDS, inst[S_LINE][2] = 4;
    // the line's labels (lay09 is the last one the edit copies) and its frames
    const uint32_t a = PUT(0, 12, 1);
    PUT(0, 0, 7, 12 + 44, 0, 16, 0, 0, 0, 0, 0);
    PUT(0, 0, 0, 45 | (END - 1) << 16);
    put("lay09", 6);
    recs[S_LINE][2] = a - B;
    recs[S_LINE][5] = PUT(4, END - 1, 0, 45) - B;
    w32(&B_, B, put(recs, sizeof recs) - B);
    w32(&B_, B + 8, put(inst, sizeof inst) - B);
    w32(&B_, B + 12, put(nums, 2 * (SYMBOLS - 1)) - B);
    *n = B_.n;
    uint8_t *exact = malloc(B_.n);
    memcpy(exact, B_.d, B_.n);
    free(B_.d);
    return exact;
}

static int bad;
#define WANT(x) do { if (!(x)) bad++, printf("line %d: %s\n", __LINE__, #x); } while (0)

// What the copy must have; the symbols behind the new one have moved up by one.
static void look(uint8_t *d, size_t n) {
    Lay L = {d, n, n, 0}, *l = &L;
    const uint32_t added = S_ROW + KIDS, line = S_LINE + 1;
    WANT(u32(l, ssec(l) + 4) == SYMBOLS + 1 && find(l, "mc_SubMenuTitle01") == (int)added - 1);
    WANT(find(l, "mc_SubMenuTitle10") == (int)added && find(l, "mc_FrameSub") == (int)line && find(l, "nine") == SYMBOLS);
    // the row, one pitch under the 09 row
    const size_t b = tsec(l), t9 = track(l, child_track(l, S_LIST, 0)), t10 = track(l, child_track(l, S_LIST, KIDS));
    WANT(u32(l, part(l, S_LIST, 1) + 4) == KIDS + 1 && u32(l, b + 8) == KIDS + 5);
    const float y9 = f32(l, b + u32(l, t9 + 8) + 4), y10 = f32(l, b + u32(l, t10 + 8) + 4);
    WANT(y10 > y9 + 0.0249f && y10 < y9 + 0.0251f && f32(l, b + u32(l, t10 + 8)) == 0.5f);
    // the display lists name the symbols by their new numbers
    size_t a = part(l, S_LIST, 3);
    WANT(u32(l, a) == KIDS + 1 && u32(l, a + 8) == KIDS + 1);
    for (uint32_t k = 0; k <= KIDS; k++) WANT(u16(l, a + u32(l, a + 4) + 12 * (size_t)k + 6) == S_ROW + k && u16(l, a + u32(l, a + 12) + 2 * (size_t)k) == k);
    a = part(l, S_TOP, 3);
    WANT(u16(l, a + u32(l, a + 4) + 6) == S_LIST && u16(l, a + u32(l, a + 4) + 12 + 6) == line);
    // the instance table: children, the first one's place, symbols below, parent
    const size_t it = ssec(l) + u32(l, ssec(l) + 8), nums = ssec(l) + u32(l, ssec(l) + 12);
    const uint32_t want[3][5] = {{S_TOP, 2, 1, SYMBOLS - 1, 0}, {S_LIST, KIDS + 1, 3, KIDS + 1, S_TOP}, {line, 4, 3 + KIDS + 1, 4, S_TOP}};
    WANT(u32(l, it + 8) == SYMBOLS);
    for (int i = 0; i < 3; i++) for (uint32_t w = 0; w < 4; w++) WANT(u32(l, it + 32 * (size_t)want[i][0] + 4 * (size_t)w) == want[i][w + 1]);
    WANT(u32(l, it + 32 * (size_t)added) == 0 && u32(l, it + 32 * (size_t)added + 12) == S_LIST);
    WANT(u16(l, nums) == S_TOP && u16(l, nums + 2) == S_LIST && u16(l, nums + 4) == line && u16(l, nums + 2 * (3 + KIDS)) == added && u16(l, nums + 2 * (SYMBOLS - 1)) == SYMBOLS);
    // the line: lay09 as it was, lay10 behind it, two pictures shown again there, the second four rows down
    const size_t r9 = label(l, line, "lay09"), r10 = label(l, line, "lay10"), labels = part(l, line, 2);
    WANT(r9 && r10 && u32(l, r10 + 8) == 8);
    WANT(u32(l, labels + u32(l, r9 + 12) + 12) == (45 | (END - 1) << 16) && u32(l, labels + u32(l, r10 + 12) + 12) == (F10 | (NEW_END - 1) << 16));
    for (uint32_t k = 0; k < 4; k++) {
        const size_t t = track(l, child_track(l, line, k));
        WANT(u32(l, t + 0x38) == NEW_END && u32(l, t) == (k < 2 ? 3u : 2u));
        if (k < 2) WANT(u32(l, b + u32(l, t + 4) + 8) == F10 && u32(l, t + 0x34) == F10);
    }
    const size_t six = track(l, child_track(l, line, 1)), at = b + u32(l, six + 8);
    WANT(f32(l, at + 12) > f32(l, at + 4) + 0.0999f && f32(l, at + 12) < f32(l, at + 4) + 0.1001f);
    WANT(!l->bad);
}

static int edits(const uint8_t *d, size_t n, size_t *on) {
    const char *why;
    uint8_t *o = party_layout_edit(d, n, on, &why);
    free(o);
    return o != NULL;
}

int main(void) {
    size_t n, on = 0;
    const char *why = NULL;
    uint8_t *good = build(&n), *o = party_layout_edit(good, n, &on, &why);
    if (!o) printf("the made-up layout is refused: %s\n", why), bad++;
    else {
        look(o, on);
        WANT(!edits(o, on, &on));   // a copy of ours is not edited again
        free(o);
    }
    // cut short: refused, but for the last tables, where the edit's own new data stands by the time they are read
    for (size_t k = 0; k < n; k++) {
        uint8_t *d = malloc(k ? k : 1);
        memcpy(d, good, k);
        WANT(!edits(d, k, &on) || k > n - 100);
        free(d);
    }
    // one word changed; some of these files are still good ones, so only the sanitizer and a crash tell
    int changed = 0, still = 0;
    for (size_t k = 8; k + 4 <= n; k += 4) {
        uint32_t was;
        memcpy(&was, good + k, 4);
        const uint32_t with[] = {0, 1, 2, was + 1, was - 1, was ^ 0x10000, 200, 4096, (uint32_t)n - 4, (uint32_t)n, 0x7fffffff, 0x80000000, 0xfffffffc, 0xffffffff};
        for (size_t w = 0; w < sizeof with / sizeof *with; w++) {
            memcpy(good + k, &with[w], 4);
            changed++, still += edits(good, n, &on);
        }
        memcpy(good + k, &was, 4);
    }
    WANT(still > 0 && still < changed);
    free(good);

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
        uint8_t *o = party_layout_edit(d, n, &on, &why);
        if (o) { made++; free(o); }
        free(d);
    }
    // the edge cases: too short, wrong magic, wrong version
    uint8_t small[64] = "LAGP";
    int refused = !party_layout_edit(small, 8, &on, &why) && !party_layout_edit(small, 64, &on, &why);
    memcpy(small, "XXXX", 4);
    refused = refused && !party_layout_edit(small, 64, &on, &why);
    WANT(!made && refused);
    printf("%d failures; %d random layouts, %d with a word changed\n", bad, runs, changed);
    return bad != 0;
}
