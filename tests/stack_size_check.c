// runtime/stack_size.c for tests/stack_size_test.py: the game's two compares and the quantity box's sums
// (recomp/stack_size.py) replayed over every item type and count, on and off, and the catalog declaration's values.
#include "../runtime/mod_catalog_features.c"
#include "../runtime/mod_carry_rows.c"
#include "../runtime/mod_switch.c"
#include "../runtime/stack_size.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

const char rt_game_name[] = GAME;
static int on;
static unsigned version;
// the mod's switch and the environment, as mod_switch.c asks for them; the mod has no choices, so none may be asked for
static const char *env_word;
static int pages_read;
int cfg_from_env(const char *key) { return !strcmp(key, "XCX_STACK_SIZE") && env_word; }
const char *cfg_get(const char *key) { return cfg_from_env(key) ? env_word : NULL; }
int mod_state_feature(const char *feature, char *owner, size_t cap) { return (void)owner, (void)cap, !strcmp(feature, "stack-size") && on; }
uint32_t mod_state_features_version(void) { return version; }
uint32_t mod_data_pages_version(void) { return version; }
int mod_data_page_value(const char *folder, const char *field, int *type, int *val, char *option, size_t cap) {
    (void)folder, (void)field, (void)type, (void)val, (void)option, (void)cap;
    return pages_read++, 0;
}
void rt_log(const char *fmt, ...) { (void)fmt; }
const char *menu_text(UiTextId id) { (void)id; return "text"; }

// can-add main+0x13d518: ubfx, [hook], cmp #99, cset lo
static int can_add(uint32_t type, uint32_t word) { return stack_size_seen(type, word >> 19 & 0xff) < 99; }
// add main+0x13d0c4: ubfx, [hook], cmp #98, b.hi; lsl #19, [hook], add 1 << 19, orr the rest of the word
static int add(uint32_t *word) {
    if (stack_size_seen(*word >> 13 & 63, *word >> 19 & 0xff) > 98) return 0;
    *word = ((*word & 0x7f80000u) + (1u << 19)) | (*word & 0xf807ffffu);
    return 1;
}

// main+0x6ce6dc..0x6ce784: the amount after up or down in a column (10 or 1) of a box that takes 1..most
static int step(uint32_t mode, int amount, int column, int most, int down, int hooked) {
    int over = amount / column, rest = amount % column, group = over / 10 * 10;
    int next = group + (over - group + (down ? 9 : 11)) % 10;
    if (hooked) next = (int)stack_size_box_step(mode, (uint32_t)amount, (uint32_t)column, (uint32_t)most, down, (uint32_t)next);
    int v = next * column + rest;
    if (v < 1) return amount == 1 ? most : 1;
    return v > most ? (amount == most ? 1 : most) : v;
}

static int box(uint32_t most) {
    int bad = 0;
    for (uint32_t held = 0; held < 256; held++) {
        const int room = (int)(stack_size_box_most(held) - held);
        if (room != (held < most ? (int)(most - held) : 0)) bad++;
        const uint32_t seen = stack_size_box_held(held);   // after a purchase: cmp #99, b.lt, else 99 - held
        if ((seen < 99 ? 1 : 99 - (int)seen) != (held < most)) bad++;
    }
    return bad;
}

static int steps(void) {
    int bad = 0;
    for (int most = 1; most < 256; most++) {
        for (uint32_t mode = 0; mode <= 5; mode++) {
            const int ours = (mode == 0 || mode == 3) && most > 99;
            for (int n = 1; n <= most; n++)
                for (int k = 0; k < 4; k++) {
                    const int col = k & 1 ? 10 : 1, down = k >> 1, v = step(mode, n, col, most, down, 1);
                    if (v < 1 || v > most) bad++;
                    if ((!ours || col == 1) && v != step(mode, n, col, most, down, 0)) bad++;
                    const int to = down ? n - 10 : n + 10;
                    if (ours && col == 10 && to >= 1 && to <= most && v != to) bad++;
                }
            if (!ours) continue;
            char got[256] = {0};   // every amount can be reached from 1
            int todo[256], n = 1;
            for (got[1] = 1, todo[0] = 1; n;)
                for (int from = todo[--n], k = 0; k < 4; k++) {
                    const int v = step(mode, from, k & 1 ? 10 : 1, most, k >> 1, 1);
                    if (!got[v]) got[v] = 1, todo[n++] = v;
                }
            for (int v = 1; v <= most; v++) bad += !got[v];
        }
    }
    return bad;
}

// The Material Market's box took 98 + 112 with the mod on; the mod is off before Trade, or before the copies come. The game has
// taken the tickets for all of them (main+0x6ced90), then adds one at a time (main+0x6e7024..0x6e7054).
static int trade(void) {
    int bad = 0;
    for (uint32_t held = 0; held < 255; held++) {
        uint32_t w = 0x123u | STACK_SIZE_MATERIAL << 13 | held << 19;
        on = 1, version++;
        const uint32_t paid = stack_size_box_most(held) - held;
        on = 0, version++;
        uint32_t got = 0;
        stack_size_trade(1);
        for (uint32_t i = 0; i < paid; i++) got += (uint32_t)add(&w);
        if (stack_size_of(27) != 99) bad++;   // materials only
        stack_size_trade(0);
        if (got != paid || (w >> 19 & 0xff) != held + paid || w >> 27) bad++;
        if (stack_size_of(STACK_SIZE_MATERIAL) != 99 || add(&w)) bad++;   // off again right after
    }
    return bad;
}

int main(void) {
    static const struct { const char *name; int on; const char *env; uint32_t most; } set[] = {
        {"off", 0, NULL, 99}, {"on", 1, NULL, 255}, {"env 255", 0, "255", 255},
        {"env original", 1, "original", 99}};
    int bad = 0;
    for (size_t s = 0; s < sizeof set / sizeof *set; s++) {
        on = set[s].on, env_word = set[s].env, version++;
        for (uint32_t type = 1; type < 64; type++) {
            int covered = !strcmp(GAME, "2.0.0") && ((type >= 25 && type <= 28) || type == 30 || type == 31);
            uint32_t most = covered ? set[s].most : 99;
            if (stack_size_of(type) != most) bad++;
            if (stack_size_most(type, 99) != most || stack_size_most(type, 1) != 1) bad++;
            for (uint32_t n = 0; n < 256; n++) {
                const uint32_t w = 0x123u | type << 13 | n << 19 | 0xa8000000u;   // flags above the count, "junk" too
                uint32_t after = w;
                const int took = add(&after);
                if (can_add(type, w) != (n < most) || took != (n < most)) bad++;
                if (after != (took ? w + (1u << 19) : w)) bad++;   // one more, nothing else touched
            }
        }
        bad += box(stack_size_of(26));
        printf("%s most %u\n", set[s].name, stack_size_of(26));
    }
    bad += steps();
    env_word = NULL;
    if (!strcmp(GAME, "2.0.0")) bad += trade();
    if (pages_read) printf("a setting is asked for\n"), bad++;
    const CatFeature *f = cat_feature_find("stack-size");   // a mod with a folder declares only its health
    char why[64];
    printf("feature health=%d", f->health(why, sizeof why));
    printf("\nbad %d\n", bad);
    return bad != 0;
}
