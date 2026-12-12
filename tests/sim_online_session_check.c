// Host check of the squad session (runtime/sim_online.c: online_session, online_ext_session, online_ext_on): whose
// squad each reports, above all with both on (Hybrid). Run by tests/sim_online_session_test.py. No game files.
#include <stdarg.h>
#include <stdio.h>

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
int online_owner(int opt) { (void)opt; return OWN_GAME; }
int online_route_apply(void) { return 0; }
void online_route_close(void) {}
int rt_patch_set(const char *name) { (void)name; return -1; }
int rt_patch_enabled(int set) { (void)set; return 0; }
void rt_patch_switch(int set, int on) { (void)set, (void)on; }
void *rt_patch_page(void) { return NULL; }
int rt_world_loaded(void) { return 0; }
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

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void) {
    CHECK(online_session() == SESSION_NONE && !online_ext_on());

    // The add-on's session alone.
    online_ext_session(1);
    CHECK(online_session() == SESSION_EXT && online_ext_on() == 1);
    online_ext_session(0);
    CHECK(online_session() == SESSION_NONE && !online_ext_on());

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

    if (fails) return 1;
    printf("ok: sim_online.c squad session\n");
    return 0;
}
