// runtime/mod_choice.c with libraries made of real modules (tests/mod_choice_test.py): the order of mods that decide, what odd modules do, that nothing
// of a question is left for the next, and the answers of the examples.
#include "../../runtime/mod_choice.c"
#include "../../runtime/squad_question.c"
#include "../../runtime/game_facts.h"
#include <stdarg.h>
uint32_t game_fact(uint32_t what, uint32_t row, uint32_t i) { return (void)what, (void)row, (void)i, 0; }   // its test: tests/game_facts_test.py
static int fails;
#define WANT(ok, ...) do { if (!(ok)) { fails++; printf("line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static char said[1 << 16], root[1000];
void rt_log(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    const size_t n = strlen(said);
    vsnprintf(said + n, sizeof said - n - 1, fmt, a);
    strcat(said, "\n");
    va_end(a);
}
static int heard(const char *s) { const int y = strstr(said, s) != NULL; if (!y) printf("it said: %s\n", said); said[0] = 0; return y; }

static const char *on[6];
static uint32_t gen = 1, loads = 1, switches;
static int lines, told = -1, times_told;
void mod_status_set(const char *id, UiTextId text, const int32_t *args, int n) { (void)id, (void)args, (void)n; lines += text == UI_MODS_STATUS_NOT_DECIDING; }
const char *romfs_mods_dir(void) { static char d[1100]; snprintf(d, sizeof d, "%s/mods", root); return d; }
int romfs_mods_enabled(char (*ids)[65], int cap) { int n = 0; for (int i = 0; i < 6 && n < cap; i++) if (on[i]) snprintf(ids[n++], 65, "%s", on[i]); return n; }
uint32_t romfs_mods_generation(void) { return gen; }
uint32_t mod_state_switches(void) { return switches; }
uint32_t mod_state_save_loads(void) { return loads; }
int mod_ids_id_of(const char *folder, char out[64]) { snprintf(out, 64, "%s", folder); return 1; }
void rt_mods_shutdown(void) {}   // the platform ends the mods on its way out
// mod_store.c's neighbors: no save is in play, only what the parts share counts here
int rt_world_loaded(void) { return 1; }
int mod_capabilities_ready(void) { return 1; }
int mod_state_on(void) { return 1; }
int mod_state_same_play(void) { return 0; }
uint32_t mod_state_loads(void) { return loads; }
int mod_state_owner_on(const char *id) { (void)id; return 1; }
int mod_state_value(const char *id, const char *name, uint32_t *v) { (void)id, (void)name, (void)v; return 0; }
void mod_state_set_value(const char *id, const char *name, uint32_t v) { (void)id, (void)name, (void)v; }
int mod_state_count_values(const char *id, const char *start) { (void)id, (void)start; return 0; }
static void changed(int n) { told = n, times_told++; }
static int told_player, times_player;
static SquadChooser *asks[2];   // what squad_question.c gives the executor: for the squad, for the player's own
void squad_choose(SquadChooser *fn, int whom) {
    if (whom & CHOOSE_SQUAD) asks[0] = fn, changed(fn != NULL);
    if (whom & CHOOSE_PLAYER) asks[1] = fn, told_player = fn != NULL, times_player++;
}
void squad_choice_recent(SquadSelf *s, int who) { (void)s, (void)who; }
static void mods(const char *a, const char *b) { on[0] = a, on[1] = b, gen++, mod_choice_update(); }
static void next_frame(void) { memset(window, 0, sizeof window); }

static int by_mods(const SquadFight *f, SquadSelf *s, SquadAnswer *out) { return from_mods(f, s, out); }

static uint32_t answer[64];
static int shown, shown_to[MOD_CHOICE_MAX];
static void showing(int who, void *arg) { *(int *)arg += 1, shown_to[(shown - 1) % MOD_CHOICE_MAX] = who; }
static int ask_odd(uint32_t key, uint32_t *n) {
    static const uint32_t fight[4] = {7, 8, 9, 10};
    WasmQuestion q = {.key = key, .nblocks = 1, .block = {{fight, sizeof fight}}, .answer = answer, .cap = sizeof answer};
    memset(answer, 0, sizeof answer);
    shown = 0;
    const int who = mod_choice_ask(MOD_CHOICE_SQUAD, &q, showing, &shown);
    *n = q.n;
    return who;
}

static void odd_ones(void) {
    static const struct { const char *mod, *says; } broken[] = {{"odd1", "used more steps than it may"}, {"odd2", "outside its memory"}, {"odd3", "another part of the mod"},
                                                                {"odd4", "another part of the mod"}, {"odd8", "called itself too deep"}};
    uint32_t n;
    mods("odd0", NULL);
    for (uint32_t k = 1; k < 4; k++) {
        next_frame();
        WANT(ask_odd(k, &n) > 0 && n == 24 && answer[0] == 1 && answer[1] == k && answer[2] == ~0u && answer[3] == 16 && answer[4] == 0,
             "question %u: %u bytes: %u %u %u %u %u", k, n, answer[0], answer[1], answer[2], answer[3], answer[4]);
    }
    for (size_t i = 0; i < sizeof broken / sizeof *broken; i++) {
        mods(broken[i].mod, NULL);
        said[0] = 0, told = lines = 0, next_frame();
        WANT(told == 0, "told");
        times_told = 0;
        WANT(ask_odd(1, &n) == 0 && !n && told == 0 && times_told == 1, "%s: %d, told %d", broken[i].mod, (int)n, times_told);   // at once, in the question
        WANT(!said[0], "said in the question: %s", said);
        next_frame();
        WANT(ask_odd(1, &n) == 0, "%s: asked again", broken[i].mod);
        mod_choice_update();
        WANT(heard(broken[i].says) && lines == 1, "%s: %d lines", broken[i].mod, lines);
        loads++, mod_choice_update();
        WANT(told == 1, "%s: not back with the next save", broken[i].mod);
        next_frame(), ask_odd(1, &n), loads++, lines = 0, said[0] = 0, mod_choice_update();   // it stops, and a save loads before anybody was told
        WANT(told == 1 && !lines && heard(broken[i].says), "%s: %d lines on the row of a mod that decides again", broken[i].mod, lines);
        said[0] = 0;
    }
    // the first in load order that does not pass; one that stops leaves the question to the next one, but not the same question
    mods("odd5", "odd0"), next_frame();
    WANT(ask_odd(1, &n) > 0 && n == 24, "a mod with nothing to say was not passed over");
    mods("odd6", "odd0"), next_frame();
    WANT(ask_odd(1, &n) > 0 && n == 24, "a mod that passed was not passed over");
    WANT(shown == 2 && shown_to[0] != shown_to[1] && shown_to[0] == deciders[0].number && shown_to[1] == deciders[1].number, "each mod's number before it is asked: %d", shown);
    WANT(!answer[6] && !answer[49], "what it had answered stays behind the next one's: %x %x", answer[6], answer[49]);
    mods("odd2", "odd0"), next_frame(), times_told = 0;
    WANT(ask_odd(1, &n) == 0 && told == 1 && times_told == 1, "what the first one held stays");
    WANT(ask_odd(1, &n) > 0 && n == 24, "the second does not follow");
    mods("odd0", "odd2");
    const int first = ask_odd(1, &n);
    mods("odd2", "odd0"), next_frame();
    ask_odd(1, &n);
    WANT(first > 0 && ask_odd(1, &n) == first, "another number for the same module");
    // a frame's worth: four of these, and the next frame again
    mods("odd7", NULL);
    int took = 0;
    for (int i = 0; i < 8; i++) {
        next_frame();
        WANT(ask_odd(1, &n) > 0, "a long one in a frame of its own");
    }
    next_frame();
    window[0].from = plat_now_ns();
    for (int i = 0; i < 8; i++) {
        const int who = ask_odd(1, &n);
        took += who > 0;
        WANT(who > 0 || who == -1, "%d", who);
    }
    WANT(took >= 3 && took <= 5, "%d in one frame", took);
    // one that passes at once, with 256 KB to put back each time
    mods("odd10", NULL);
    next_frame(), window[0].from = plat_now_ns(), took = 0;
    while (took < 100 && ask_odd(1, &n) == 0) took++;
    WANT(took >= 7 && took <= 9, "%d large ones in one frame", took);
    mods("odd11", NULL), next_frame();
    WANT(ask_odd(1, &n) == 0 && !n, "an answer of no bytes counts");
    // it breaks and is taken out before anybody was told
    mods("odd1", NULL), next_frame(), said[0] = 0, ask_odd(1, &n), mods(NULL, NULL);
    WANT(strstr(said, "used more steps than it may"), "why it stopped is never said: %s", said);
    said[0] = 0;
    mods("odd9", NULL);
    WANT(told == 0 && heard("more memory than the 256 KB") && lines, "more memory than it may have");
    mods("odd0", "twin"), next_frame();
    WANT(heard("same file"), "one file twice");
    WANT(ask_odd(1, &n) > 0 && ndeciders == 1, "the first of two with one file");
    mods("no-requires", "no-file");
    WANT(strstr(said, "needs \"requires\": [\"mod-choices\"]") && heard("not there"), "mistakes");
    mods("no-question", "bad-name");
    WANT(strstr(said, "answers no question") && heard("is the name of a .wasm file"), "mistakes");
    mods(NULL, NULL);
}

static void heals(void) {
    SquadFight f = {.mate[0] = {.flags = MATE_HERE, .hp = 100}, .mate[1] = {.flags = MATE_HERE, .hp = 60}};
    SquadSelf s = {.me = 1, .slot = {{.art = 9, .soul = 5, .charge = 1}, {.art = 97, .soul = 5, .objections = SQUAD_RECHARGING}, {.art = 114, .soul = 5, .charge = 1}}};
    SquadAnswer a = {0};
    mods("heal-first", NULL), next_frame();
    WANT(by_mods(&f, &s, &a) == 0 && !a.n, "nobody is hurt");
    f.mate[0].hp = 50;
    WANT(by_mods(&f, &s, &a) == 0, "half is not under half");
    f.mate[0].hp = 49;
    WANT(by_mods(&f, &s, &a) > 0 && a.n == 1 && a.order[0].kind == ORDER_ART && a.order[0].slots == 4, "slots %d", a.order[0].slots);
    for (int why = 1; why < 256; why <<= 1) {   // an order that can't be carried out would hold the game's own arts back
        next_frame(), s.slot[2].objections = (uint16_t)why;
        WANT(by_mods(&f, &s, &a) == 0, "an art the game objects to (%d)", why);
    }
    s.slot[2].objections = 0, next_frame();
    static const uint8_t left_out[] = {0, MATE_HERE | MATE_DOWN, MATE_HERE | MATE_SKELL};
    for (size_t i = 0; i < sizeof left_out; i++) {
        f.mate[0].flags = left_out[i];
        WANT(by_mods(&f, &s, &a) == 0, "flags %d", left_out[i]);
    }
    f.mate[0].flags = MATE_HERE, f.mate[0].hp = -1;
    WANT(by_mods(&f, &s, &a) == 0, "HP not known");
    mods(NULL, NULL);
}

static void focuses(void) {
    SquadFight f = {.foes = 3, .leader_foe = -1};
    SquadSelf s = {.me = 2};
    SquadAnswer a = {0};
    mods("focus-fire", NULL), next_frame();
    WANT(by_mods(&f, &s, &a) == 0, "the player fights nobody");
    f.leader_foe = 2, memset(&a, 0xff, sizeof a);
    WANT(by_mods(&f, &s, &a) > 0 && a.n == 1 && a.order[0].kind == ORDER_GAME && a.order[0].foe == 2 && a.order[0].part == ORDER_PART_BREAK, "kind %d foe %d", a.order[0].kind, a.order[0].foe);
    WANT(!a.mine && !a.order[1].tag && !a.order[SQUAD_ORDERS - 1].tag, "what a short answer leaves off is not 0");

    // the player's own character, while the mod's script says so
    mods("auto-battle", NULL), next_frame();
    ModStore *script = mod_store_open("auto-battle");
    uint32_t out = 0;
    s.me = 0;
    WANT(by_mods(&f, &s, &a) == 0, "on before anybody asked for it");
    mod_store_answer(script, &(WasmKeepAsk){.what = WASM_ASK_SHARE, .name = "on", .len = 2, .from = (const uint8_t *)"\1", .n = 1}, &out);
    memset(&a, 0xff, sizeof a);
    WANT(out && by_mods(&f, &s, &a) > 0 && a.n == 1 && a.order[0].kind == ORDER_GAME && a.order[0].foe == -1, "n %d kind %d", a.n, a.order[0].kind);
    WANT(told_player && !told, "it answers for the player's own only: %d %d", told_player, told);
    s.me = 1;
    WANT(by_mods(&f, &s, &a) == 0, "a squad member is the game's");
    // each kind hears of its own only: what one holds stays while the other's come and go
    WANT(asks[1] == from_mods && !asks[0], "whom it is asked for");
    times_told = times_player = 0, mods("focus-fire", "auto-battle");
    WANT(asks[0] && asks[1] && times_told == 1 && !times_player, "one for the squad came: %d %d", times_told, times_player);
    mods("auto-battle", NULL);
    WANT(!asks[0] && asks[1] && times_told == 2 && !times_player, "and left: %d %d", times_told, times_player);
    mods("focus-fire", "auto-battle"), times_told = times_player = 0, mods("focus-fire", NULL);
    WANT(asks[0] && !asks[1] && !times_told && times_player == 1, "the player's own left: %d %d", times_told, times_player);
    // one for the squad above it is never asked about the player's own
    mods("focus-fire", "auto-battle"), next_frame();
    s.me = 0, memset(&a, 0xff, sizeof a);
    const int drives = by_mods(&f, &s, &a);
    WANT(drives > 0 && a.order[0].foe == -1 && !a.order[0].part, "foe %d", a.order[0].foe);
    s.me = 1;
    WANT(by_mods(&f, &s, &a) > 0 && a.order[0].foe == 2, "the squad is the first one's");
    s.me = 0, loads++, mod_choice_update(), next_frame();
    WANT(by_mods(&f, &s, &a) == 0, "off with the next save");
    mods("focus-fire", NULL);
    WANT(!told_player && told && !any[MOD_CHOICE_PLAYER], "nobody left for the player's own");
    mod_store_close(script);
    mods(NULL, NULL);
}

int main(int argc, char **argv) {
    (void)argc;
    snprintf(root, sizeof root, "%s", argv[1]);
    squad_question_init();
    times_told = 0;
    mod_choice_update();
    odd_ones();
    heals();
    focuses();
    printf("%d failures\n", fails);
    return fails != 0;
}
