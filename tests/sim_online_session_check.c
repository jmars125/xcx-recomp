// Host check of the squad session (runtime/sim_online.c: online_session, online_ext_session, online_ext_on): whose
// squad each reports, above all with both on (Hybrid); and of the load's online prompt (sim_prompt_answer): which mode
// each choice sets with and without a Hybrid row and a co-op add-on; and of the squad screen's first card in Co-op
// (sim_squad_card stores the card the adapter picks). Run by tests/sim_online_session_test.py. No game
// files.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "../runtime/sim_online.c"

// ---- stubs for what sim_online.c reaches
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}
// The boot and routing calls (sim_online_init, the hooked functions): the check calls none of them.
uint64_t hostfn_register(const char *name, GuestFn fn) { (void)name, (void)fn; return 0; }
const RtLoaded *ldr_module(int i) { (void)i; return NULL; }
static int route_reads;
int online_owner(int opt) { (void)opt; return OWN_GAME; }
static unsigned first_card;
unsigned rt_native_ui_first_card(void) { return first_card; }   // native_ui_adapter.c: its own test covers the rule
void rt_native_ui_route_read(void) { route_reads++; }   // native_ui_adapter.c: the card hooks read the route again
static int mode_set, applied, coop, reads;
int online_route_apply(void) { applied = mode_set; return mode_set != ONLINE_OFF; }
void online_route_close(void) {}
int rt_patch_set(const char *name) { (void)name; return -1; }
int rt_patch_enabled(int set) { (void)set; return 0; }   // the squad's own poll work stays off
void rt_patch_switch(int set, int on) { (void)set, (void)on; }
static uint8_t page[0x1000];
void *rt_patch_page(void) { return page; }
static int world;
int rt_world_loaded(void) { return world; }
int test_key_set(const char *name) { (void)name; return 0; }
const char *test_key(const char *name) { (void)name; return NULL; }
void session_answers_log(void) {}
void party_slots_reset(void) {}
// The squad's BLADEs (sim_roster.c, sim_build.c, sim_looks.c): the Player List records, which the check never fills.
int sim_roster_squad(const char **names, int *divs, int *ids, int cap) { (void)names, (void)divs, (void)ids, (void)cap; return 0; }
void sim_roster_look_key(int id, uint64_t *key, int *sex_hint) { (void)id, *key = 0, *sex_hint = 0; }
int sim_build_level(int id) { (void)id; return 1; }
void sim_build_init(Cpu *c) { (void)c; }
void sim_build_put(uint8_t *block, uint64_t key) { (void)block, (void)key; }
void sim_looks_init(Cpu *c) { (void)c; }
void squad_local_poll(Cpu *c) { (void)c; }
void sim_look_put(uint8_t *avatar, uint64_t key, int sex_hint) { (void)avatar, (void)key, (void)sex_hint; }
int sim_looks_ready(void) { return 1; }
int sim_build_ready(void) { return 1; }
static int env_set, saves;
static unsigned ver;
static char set_to[16];
int online_coop_available(void) { return coop; }
int online_mode_setting(void) { reads++; return mode_set; }
int online_mode(void) { return applied; }
void cfg_set(const char *name, const char *value) {
    if (!strcmp(name, "XCX_ONLINE_MODE")) snprintf(set_to, sizeof set_to, "%s", value);
}
int cfg_save(void) { return ++saves; }
int cfg_from_env(const char *name) { (void)name; return env_set; }
unsigned cfg_version(void) { return ver; }
void sim_text_refresh(void) {}
void sim_text_poll(void) {}
int sim_text_tried(void) { return 0; }
int sim_text_prompt_ready(void) { return 0; }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
_Noreturn void rt_fatal(const char *fmt, ...) { puts(fmt); exit(1); }

// The prompt's answer: x20 the choice (1-based) as the box gives it; returns the mode set ("" none) and x20 after.
static const char *answer(unsigned pick, int hybrid_row, int with_coop, uint64_t *x20) {
    static uint64_t owner = 0x1234;
    Cpu c;
    memset(&c, 0, sizeof c);
    c.x[20] = pick;
    c.x[21] = (uint64_t)(uintptr_t)&owner;
    coop = with_coop;
    mode_set = hybrid_row ? ONLINE_HYBRID : ONLINE_OFF;
    prompt_page();
    memcpy(page + PROMPT_HYBRID_SHOWN, page + PROMPT_HYBRID, 4);   // as the box's build stores it
    set_to[0] = 0;
    sim_prompt_answer(&c);
    *x20 = c.x[20];
    if (c.x[0] != owner) set_to[0] = '?';   // the replaced load of x0 must still happen
    return set_to;
}

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void) {
    CHECK(online_session() == SESSION_NONE && !online_ext_on());

    // The add-on's session alone.
    online_ext_session(1);
    CHECK(online_session() == SESSION_EXT && online_ext_on() == 1);
    online_ext_session(0);
    CHECK(online_session() == SESSION_NONE && !online_ext_on());

    // The generation moves when a session begins, not when it is told again or ends.
    unsigned gen = online_ext_generation();
    online_ext_session(1);
    CHECK(online_ext_generation() == gen + 1);
    online_ext_session(1);
    online_ext_session(5);
    CHECK(online_ext_generation() == gen + 1);
    online_ext_session(0);
    CHECK(online_ext_generation() == gen + 1);
    online_ext_session(0);
    online_ext_session(1);
    CHECK(online_ext_generation() == gen + 2);
    online_ext_session(0);

    // Hybrid: Quick Assignment's squad joined, then the add-on's session. Ours is reported first; the add-on's
    // still shows.
    join("check");
    CHECK(online_session() == SESSION_SIM && !online_ext_on());
    online_ext_session(1);
    CHECK(online_session() == SESSION_SIM && online_ext_on() == 1);
    online_ext_session(0);
    CHECK(online_session() == SESSION_SIM && !online_ext_on());

    // Leaving our squad leaves the add-on's session as it is.
    online_ext_session(7);   // any non-zero is on
    leave("check");
    CHECK(online_session() == SESSION_EXT && online_ext_on() == 1);

    // The load prompt. Three rows (no Hybrid): Simulated, Co-op, Offline.
    uint64_t x20;
    CHECK(!strcmp(answer(1, 0, 1, &x20), "simulated") && x20 == 1);
    CHECK(!strcmp(answer(2, 0, 1, &x20), "coop") && x20 == 1);
    CHECK(!strcmp(answer(3, 0, 1, &x20), "") && x20 == 2);   // the row is Off already: xcx.ini left as it is
    // Four rows while the row says Hybrid: Simulated, Co-op, Hybrid, Offline.
    CHECK(!strcmp(answer(3, 1, 1, &x20), "") && x20 == 1);   // Hybrid again: the row stays Hybrid
    CHECK(!strcmp(answer(4, 1, 1, &x20), "off") && x20 == 2);
    // Without a co-op add-on Co-op and Hybrid are grayed; were one picked anyway, it loads offline.
    CHECK(!strcmp(answer(2, 0, 0, &x20), "") && x20 == 2);
    CHECK(!strcmp(answer(3, 1, 0, &x20), "off") && x20 == 2);
    // The row on Hybrid without an add-on runs as Simulated already: picking Simulated keeps the player's row.
    CHECK(!strcmp(answer(1, 1, 0, &x20), "") && x20 == 1);
    // An answer the box can't give (0: canceled) changes nothing.
    CHECK(!strcmp(answer(0, 0, 1, &x20), "") && x20 == 0);
    // The environment sets the mode: the row is left; the game still gets an online or offline answer.
    env_set = 1;
    CHECK(!strcmp(answer(1, 0, 1, &x20), "") && x20 == 1);
    CHECK(!strcmp(answer(3, 0, 1, &x20), "") && x20 == 2);
    env_set = 0;

    // A change of the row while in a squad waits, reads the row once (not at every poll), and applies after leaving.
    online_ext_session(0);   // the checks above leave the add-on's session on
    sim_set = 0, applied = mode_set = ONLINE_OFF;
    sim_online_poll();
    join("check");
    mode_set = ONLINE_SIMULATED, ver++, reads = 0;
    for (int i = 0; i < 100; i++) sim_online_poll();
    CHECK(applied == ONLINE_OFF && sim_online_pending() && reads <= 2);
    leave("check");
    sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED && !sim_online_pending());
    // Connected by Connect to Server but not in a squad: it waits too.
    SET(connected_seen, 1);
    mode_set = ONLINE_OFF, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED && sim_online_pending());
    leave("check");
    sim_online_poll();
    CHECK(applied == ONLINE_OFF && !sim_online_pending());
    // Once the game holds a stand-in session, turning the set off (Off) waits for the next start, even after leaving;
    // a change that keeps it on (Simulated to Hybrid's stand-in, here Simulated again) is still taken.
    mode_set = ONLINE_SIMULATED, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED);
    SET(handed_out, 1);
    mode_set = ONLINE_OFF, ver++;
    for (int i = 0; i < 10; i++) sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED && sim_online_pending() == 2);
    mode_set = ONLINE_SIMULATED, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED && !sim_online_pending());
    // Every switch also has the squad screen's card hooks read the route again; a change that waits doesn't.
    int r0 = route_reads;
    SET(handed_out, 0);
    mode_set = ONLINE_OFF, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_OFF && route_reads == r0 + 1);
    SET(joined, 1);
    mode_set = ONLINE_SIMULATED, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_OFF && route_reads == r0 + 1);
    leave("check");
    sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED && route_reads == r0 + 2);
    // Co-op picked at the load's prompt: the add-on may be connecting before the world shows, so a change waits until
    // the world is left; the prompt's own answer is never held by it.
    coop = 1, mode_set = ONLINE_COOP, ver++;
    sim_online_poll();
    CHECK(applied == ONLINE_COOP && !GET(coop_load));
    static uint64_t box_owner;
    Cpu pc = {0};
    pc.x[20] = 2, pc.x[21] = (uint64_t)(uintptr_t)&box_owner;   // Co-op picked (the row already says Co-op: kept)
    memset(page + PROMPT_HYBRID_SHOWN, 0, 4);
    sim_prompt_answer(&pc);
    CHECK(GET(coop_load) && pc.x[20] == 1);
    mode_set = ONLINE_SIMULATED, ver++;
    for (int i = 0; i < 5; i++) sim_online_poll();
    CHECK(applied == ONLINE_COOP && sim_online_pending() == 1);
    CHECK(apply_blocked(ONLINE_OFF, 1) == 0);
    world = 1;   // the world shows (in the world in Co-op: still held), then the player goes back to the title
    sim_online_poll();
    CHECK(applied == ONLINE_COOP && GET(coop_load));
    world = 0;
    sim_online_poll();
    CHECK(applied == ONLINE_SIMULATED && !sim_online_pending() && !GET(coop_load));
    // The add-on's connect step answered by the screen hooks starts the hold too (a load whose prompt isn't ours).
    online_addon_connecting();
    CHECK(GET(coop_load));
    SET(coop_load, 0);
    coop = 0;
    sim_set = -1;

    // The squad screen's constructor: the hook does the store it replaced, with the card the adapter picks.
    static uint8_t screen[0x100];
    Cpu sc = {0};
    sc.x[19] = (uint64_t)(uintptr_t)screen;
    uint32_t sel;
    for (unsigned want = 0; want < 3; want++) {
        first_card = want;
        memset(screen + 0x90, 0xff, 4);   // the constructor's object is not zeroed yet
        sim_squad_card(&sc);
        memcpy(&sel, screen + 0x90, 4);
        if (sel != want) printf("FAIL squad screen first card: %u, want %u\n", sel, want), fails++;
    }

    if (fails) return 1;
    printf("ok: sim_online.c squad session, load prompt and the switch in the run\n");
    return 0;
}
