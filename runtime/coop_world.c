// The room's owner's clock and weather on the other games (docs/sim-online/world.md).
//
// In an online mission the host's game sends both to the others itself: its set-time routine main+0xed8b0 sends
// session message 0xd (hour, minute) when its flag is set and the game is the host of a session (main+0xeda60), and its
// weather routine main+0xe2964 sends message 0x28 (area, row, type, duration) when it changes the weather
// (main+0xe2a3c). On the other games the message handler main+0x44266c calls main+0xed8b0(hour, minute, 0) for 0xd
// (main+0x442708) and main+0xe4110(manager, area, row, type, duration) for 0x28 (main+0x442f30), and the weather
// lottery does not run on a game that is in a session and is not its host (main+0xe42a4, main+0xe45cc). Both messages
// are a mission's own records, which a session in the open world does not queue (rt_coop_record_queue, main+0x4568d0),
// and a mission sends them once at its start, when every player loads the same place. Here two different saves stay
// together for hours, so the owner's game sends the values as the adapter's own message for as long as the room is
// there (coop_game.c), and this file reads and applies them with the same two routines.
#include "coop_world.h"

#include "coop_guest.h"

// The clock: a float at *(main+0x1d56048) + 0x30, 1800 a game hour, behind its "constructed" byte at *(main+0x1d56040)
// (as the clock's getter main+0x1e7e34 reads it).
static int clock_minute(uint16_t *minute) {
    uint64_t guard = coop_u64(COOP_MAIN(0x1d56040), 0), clock = coop_u64(COOP_MAIN(0x1d56048), 0);
    float value = -1;
    uint8_t made = 0;
    if (!coop_read(guard, &made, 1) || !(made & 1) || !coop_pointer(clock) ||
        !coop_read(clock + 0x30, &value, sizeof value))
        return 0;
    if (!(value >= 0.0f) || !(value < 43200.0f)) return 0;
    *minute = (uint16_t)((unsigned)(value / 30.0f) % COOP_WORLD_DAY);
    return 1;
}

// The weather manager, *(main+0x1df5970), and its current type, the word at *(manager + 0x18) + 0xc (written by
// main+0xe39c0, which main+0xe4110 calls).
static uint64_t weather_manager(void) {
    uint64_t manager = coop_u64(COOP_MAIN(0x1df5970), 0);
    return coop_pointer(manager) && !(manager & 7) && coop_pointer(coop_u64(manager, 0x18)) ? manager : 0;
}
static int weather_type(uint16_t *type) {
    uint64_t manager = weather_manager();
    uint32_t value = manager ? coop_u32(coop_u64(manager, 0x18), 0xc) : 0;
    if (!manager || value > UINT16_MAX) return 0;
    *type = (uint16_t)value;
    return 1;
}

int coop_world_read(CoopWorld *now) {
    return clock_minute(&now->minute) && weather_type(&now->weather);
}

unsigned coop_world_apply(Cpu *c, const CoopWorld *want) {
    unsigned done = 0;
    uint16_t minute = 0, type = 0;
    if (clock_minute(&minute) && coop_world_clock_differs(want->minute, minute)) {
        // as the handler of message 0xd does: no flag, so this game sends nothing on
        coop_call(c, COOP_MAIN(0xed8b0), want->minute / 60u, want->minute % 60u, 0, 0, 0);
        done |= COOP_WORLD_SET_CLOCK;
    }
    if (want->weather && weather_type(&type) && type != want->weather) {
        // as the handler of message 0x28 does; main+0xe4110 reads only the type and the duration (0: at once)
        uint64_t x4 = c->x[4];
        c->x[4] = 0;
        coop_call(c, COOP_MAIN(0xe4110), weather_manager(), 0, 0, want->weather, 0);
        c->x[4] = x4;
        done |= COOP_WORLD_SET_WEATHER;
    }
    return done;
}
