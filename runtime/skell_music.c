#include "cfg.h"
#include "cpu.h"
#include "host.h"
#include <string.h>

extern const char rt_game_name[];

static int flight_off;        // Skell flight music: force the area track
static unsigned cfg_seen = ~0u;

int rt_skell_music_available(void) { return !strcmp(rt_game_name, "2.0.0"); }

// Call once per frame alongside rt_battle_music_update().
void rt_skell_music_update(void) {
    unsigned v = cfg_version();
    if (v == cfg_seen) return;
    cfg_seen = v;
    int want = !strcmp(cfg_value("XCX_SKELL_FLIGHT_MUSIC"), "keep_area");
    if (want == flight_off) return;
    rt_log("flight music: %s", want ? "keep_area" : "original");
    __atomic_store_n(&flight_off, want, __ATOMIC_RELEASE);
}

// Before BattleDirector updates the Skell flight track (main+0xe0ad4, x0 = director, w1 = flying):
// forcing w1 = 0 clears +0x1d8/+0x258 and lets 0xdd9d4 fall back to the area's field music.
void rt_skell_music_flight(Cpu *c) {
    if (__atomic_load_n(&flight_off, __ATOMIC_ACQUIRE)) c->x[1] = 0;
}