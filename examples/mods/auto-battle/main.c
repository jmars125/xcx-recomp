// Hold Minus, and the game's own AI fights for the character you control; hold it again to stop. The stick, an art and a foe you pick go first.
// clang --target=wasm32 -O2 -nostdlib -ffreestanding -I tools/wasm_mod -Wl,--no-entry,-z,stack-size=8192,--max-memory=131072 main.c -o main.wasm
#include "mod_api.h"
#include "squad_choice.h"
#include <stddef.h>

// ---- The script. A question has a memory of its own, so it is told with share.
static uint8_t on;

void MOD_EXPORT(on_save_loaded)(void) { on = 0, share("on", &on, sizeof on); }   // also when only the script starts again and the question runs on

void MOD_EXPORT(on_minus_held)(void) {
    on = !on;
    share("on", &on, sizeof on);
    if (on) action_toast("Auto-battle: on");
    else action_toast("Auto-battle: off");
}

// ---- The question
void MOD_EXPORT(choose_player)(void) {
    static SquadAnswer answer;
    uint8_t wanted = 0;
    if (shared("on", &wanted, sizeof wanted) != sizeof wanted || !wanted) return;
    answer.order[0] = (SquadOrder){.tag = 1, .kind = ORDER_GAME, .foe = -1};
    answer.n = 1;
    answer_block(&answer, offsetof(SquadAnswer, order[1]));
}
