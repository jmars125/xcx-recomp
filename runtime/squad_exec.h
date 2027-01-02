// Squad choices carried out (runtime/squad_exec.c): the engine asks a chooser what a squad member does next
// (squad_choice.h) and does it inside the game's own calls. With no chooser, the squad hooks stay off.
#pragma once
#include "squad_ai.h"
#include "squad_choice.h"

// The chooser: who chose, 1 to 255, with *out; 0 to leave the member to the game's own AI; -1: it could not be asked just now, so all stays
// as it is. On the game thread, once per question. s->recent is empty until squad_choice_recent fills in what became of who's own orders:
// their tags mean nothing to another.
typedef int SquadChooser(const SquadFight *f, SquadSelf *s, SquadAnswer *out);
void squad_choice_recent(SquadSelf *s, int who);
enum { CHOOSE_SQUAD = 1, CHOOSE_PLAYER = 2 };   // whom it chooses for: nobody else is asked about, or costs anything
void squad_choose(SquadChooser *fn, int whom);   // for those, now or anew: what they were told before is over. NULL: none. Any thread; it logs nothing, as it may be called inside a question
int squad_choice_drives(uint64_t ai);   // 2: a chooser picks this member's arts itself (not when it leaves them to the game); 1: it is about to be asked whether it does

// squad_view.c: the blocks, filled for the member asked (its position is s->me); 0 when there is nothing to choose on. The
// fields about orders under way are the executor's.
int squad_view(struct Cpu *c, const SquadMember *m, const uint8_t weapon[2], SquadFight *f, SquadSelf *s);
int squad_view_part(struct Cpu *c, uint32_t foe);                // the part of a foe that is nearest to breaking, as SquadFoe.part has it: its number, from 1; 0 none
float squad_view_distance(uint64_t a, uint64_t b);               // meters, -1 unknown
void squad_view_weapons(const SquadMember *m, uint8_t out[2]);   // the weapon types worn: ranged, melee
