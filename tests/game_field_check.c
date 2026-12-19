// runtime/game_field.c on its own, for tests/game_field_test.py: what hides the field's HUD, how long the game's own notice
// counts as up, and what enemy.defeated carries. No game files.
#include <stdio.h>
#include <string.h>
#include "../runtime/game_field.c"

static int fails;
static uint64_t now_ms = 5000;
uint64_t kern_now_ns(void) { return now_ms * 1000000; }
void rt_log(const char *fmt, ...) { (void)fmt; }
int rt_world_loaded(void) { return 0; }   // the rest needs the game
int movie_playing(void) { return 0; }
const RtLoaded *ldr_module(int i) { (void)i; return NULL; }
static uint32_t fired_kind, fired[3], family_noted;
static int fired_n;
void mod_event_fire(uint32_t kind, const uint32_t *a, int n) {
    fired_kind = kind, fired_n = n;
    for (int i = 0; i < 3 && i < n; i++) fired[i] = a[i];
}
int mod_toast_pending(void) { return 0; }
uint32_t game_watch_family_take(void) { const uint32_t f = family_noted; family_noted = 0; return f; }
#define WANT(cond, ...) do { if (!(cond)) fails++, printf("FAIL line %d: ", __LINE__), printf(__VA_ARGS__), puts(""); } while (0)

// A frame of the game's at a time: its notice window's state and how many wait, then our present.
static void frame(uint64_t ms, uint16_t state, uint64_t waiting) {
    static uint8_t w[0x400];
    Cpu c = {0};
    now_ms = ms;
    memcpy(w + 0x6a, &state, 2), memcpy(w + 0x58, &waiting, 8);
    c.x[0] = (uint64_t)(uintptr_t)w;
    rt_field_notice(&c);
    rt_field_update();
}

int main(void) {
    WANT(field_hud_why(4, 0, 0) && field_hud_why(0, 2, 0) && field_hud_why(0, 4, 0) && field_hud_why(0, 0, 1),
         "shown over the game's screens");
    WANT(!field_hud_why(0, 0, 0) && !field_hud_why(7, 0, 0) && !field_hud_why(32, 0, 0) && !field_hud_why(0, 1, 0), "hidden on the field");

    frame(5000, 0, 0);
    WANT(!field_notice_up(), "a notice nobody showed");
    for (uint64_t t = 6000; t < 7000; t += 16) frame(t, 5, 0);
    WANT(field_notice_up(), "the game's notice");
    frame(7000, 0, 1);
    WANT(field_notice_up(), "between two of its notices");
    now_ms = 9000, rt_field_update(), rt_field_update();   // a hitch: two seconds with no frame of the game's
    WANT(field_notice_up(), "over after a hitch");
    frame(9016, 5, 0);
    for (int i = 1; i <= 18; i++) frame(9016 + 16 * i, 0, 0);   // 288 ms
    WANT(field_notice_up(), "let go early");
    frame(9320, 0, 0);
    WANT(!field_notice_up(), "never let go");

    Cpu c = {0};
    c.x[1] = 0xabcd00001234ull;   // w1
    family_noted = 610;   // the game counted it under a family
    rt_field_defeat(&c);
    WANT(fired_kind == MOD_EV_ENEMY_DEFEATED && fired_n == 3 && fired[0] == 0x1234 && fired[1] == 610 && fired[2] == 610,
         "a defeat with a family: %u %u %u", fired[0], fired[1], fired[2]);
    family_noted = 0;   // under none: the row is its kind
    rt_field_defeat(&c);
    WANT(fired[0] == 0x1234 && fired[1] == 0 && fired[2] == 0x11234, "a defeat without one: %u %u %u", fired[0], fired[1], fired[2]);
    family_noted = 77;   // not a family's statistic
    rt_field_defeat(&c);
    WANT(fired[1] == 0 && fired[2] == 0x11234, "a statistic that is no family");
    printf("%s: %d failure(s)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
