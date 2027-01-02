// The squad fights the foe the player fights and goes for the part of it that is nearest to breaking. Which arts they use stays the game's choice.
// clang --target=wasm32 -O2 -nostdlib -ffreestanding -I tools/wasm_mod -Wl,--no-entry,-z,stack-size=8192,--max-memory=131072 main.c -o main.wasm
#include "mod_api.h"
#include "squad_choice.h"
#include <stddef.h>

void MOD_EXPORT(choose_squad)(void) {
    static SquadFight fight;
    static SquadAnswer answer;
    ask_block(0, &fight, sizeof fight);
    if (fight.leader_foe < 0) return;   // no answer: the next mod is asked, then the game decides
    answer.order[0] = (SquadOrder){.tag = 1, .kind = ORDER_GAME, .foe = fight.leader_foe, .part = ORDER_PART_BREAK};
    answer.n = 1;
    answer_block(&answer, offsetof(SquadAnswer, order[1]));
}
