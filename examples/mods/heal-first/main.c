// A squad member with a healing art that is ready uses it when somebody in the party is under half their HP. Everything else is the game's.
// clang --target=wasm32 -O2 -nostdlib -ffreestanding -I tools/wasm_mod -Wl,--no-entry,-z,stack-size=8192,--max-memory=131072 main.c -o main.wasm
#include "mod_api.h"
#include "squad_choice.h"

// Repair, Astral Heal, Recuperate, Smooth Recovery, Astral Purge. To the game they are buffs or auras like any other, so they go by their numbers.
static int heals(int art) { return art == 97 || art == 114 || art == 102 || art == 152 || art == 111; }

void MOD_EXPORT(choose_squad)(void) {
    static SquadFight fight;
    static SquadSelf self;
    static SquadAnswer answer;
    ask_block(0, &fight, sizeof fight), ask_block(1, &self, sizeof self);

    int hurt = 0;
    for (int i = 0; i < SQUAD_MATES; i++) {
        const SquadMate *m = &fight.mate[i];
        hurt |= (m->flags & MATE_HERE) && !(m->flags & (MATE_DOWN | MATE_SKELL)) && m->hp >= 0 && m->hp < 50;
    }
    SquadOrder *o = &answer.order[0];
    for (int i = 0; hurt && i < SQUAD_SLOTS; i++) {
        const SquadSlot *s = &self.slot[i];
        if (heals(s->art) && !s->objections) o->slots |= (uint8_t)(1 << i);
    }
    if (!o->slots) return;   // no answer: the next mod is asked, then the game decides
    o->tag = 1, o->kind = ORDER_ART, o->foe = -1;
    answer.n = 1;
    answer_block(&answer, sizeof answer);
}
