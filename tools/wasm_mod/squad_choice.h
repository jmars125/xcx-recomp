// The choice of a squad member's next act (docs/mod-choices.md, runtime/squad_exec.c): what a chooser is shown and what it answers. The engine
// asks one member at a time, inside the game's own battle step; the answer is a ranked list of orders, and the engine
// carries out the first one that can happen now. The blocks are plain numbers of fixed size, so that a chooser can be
// anything that reads bytes. Nothing in them is kept: each question carries the whole picture.
#pragma once
#include <stdint.h>

enum { SQUAD_MATES = 4, SQUAD_FOES = 16, SQUAD_SLOTS = 8, SQUAD_RECENT = 8, SQUAD_ORDERS = 40, SQUAD_ELEMENTS = 6, SQUAD_HIRED = 32, SQUAD_OTHER = 64 };

// status: a bit per row 1..31 of the game's buff table; bit 0: it can't be hurt.
enum { MATE_HERE = 1, MATE_DOWN = 2, MATE_OVERDRIVE = 4, MATE_SKELL = 8, MATE_LEADER = 16, MATE_AIR = 32 };
typedef struct {
    uint32_t status;
    uint16_t row;            // DEF_PcList row, 0 the avatar, SQUAD_HIRED to + 2 a hired avatar, SQUAD_OTHER each one another player brought (a Skell's: its frame)
    int16_t hp, tp, level;   // HP in percent; -1 unknown
    uint16_t aura;           // the aura on it (buff table row), 0 none
    uint8_t flags, cue;      // cue: the kind of art its Soul Voice call asks for now, 0 none
    uint8_t decoy, debuffs;
    int8_t target;           // index into foes, -1 none
    uint8_t zero[1];
} SquadMate;

enum { FOE_DOWN = 1, FOE_NAMED = 2, FOE_AIR = 4, FOE_RESISTS = 8 /* resist is known */ };
typedef struct {
    uint32_t handle, status;
    uint16_t row;            // CHR_EnList row
    int16_t hp, level;
    uint16_t aura;
    int16_t resist[SQUAD_ELEMENTS];   // percent, below 0: weak to it
    int16_t part;            // HP percent of the open appendage nearest to breaking, -1 none
    uint16_t distance;       // decimeters from the member asked, 65535 unknown or over 600 m
    uint8_t flags, debuffs;
    int8_t target;           // index into mates, -1 none, -2 someone else
    uint8_t zero[1];
} SquadFoe;

typedef struct {
    SquadMate mate[SQUAD_MATES];   // by party position, 0 the leader's place
    SquadFoe foe[SQUAD_FOES];      // the nearest first
    uint8_t foes, standing;        // entries in foe; foes standing in the whole fight
    int8_t leader, leader_foe;     // the character the player controls (mate), and its standing foe; -1 none
} SquadFight;

// The game's reasons against an art now, a bit each: 0 means that it can go off.
enum { SQUAD_NO_SLOT = 1, SQUAD_RECHARGING = 2, SQUAD_NO_TARGET = 4, SQUAD_OUT_OF_REACH = 8, SQUAD_NO_TP = 0x10,
       SQUAD_NO_WEAPON = 0x20, SQUAD_STATE = 0x40 /* toppled, stunned... */, SQUAD_ART_RUNNING = 0x80 };
typedef struct {
    uint16_t art, objections;   // BTL_ArtsList row, 0 an empty slot; the reasons above
    uint16_t buff, tp;          // the status it puts on; the TP it costs
    int8_t charge;              // 0 recharging, 1 charged, 2 and 3 its further cooldowns too, -1 unknown
    uint8_t soul, element;      // the game's kind of art: 1 melee, 2 ranged, 3 debuff, 5 buff (healing arts too), 6 aura; 1..6, 8 the weapon's own, 0 none
    uint8_t side;               // SLOT_*: where the art wants its user, when the mod positioning is on; else 0
} SquadSlot;
enum { SLOT_ANYWHERE, SLOT_BACK, SLOT_SIDE };

enum { SQUAD_QUEUED, SQUAD_USED, SQUAD_THROWN /* by the game, or not begun after four seconds */, SQUAD_WALKED /* a walk to an art's reach, whatever came of it */ };
typedef struct { uint8_t tag, outcome; uint16_t age_ms; } SquadRecent;   // tag 0: no entry. The age is real time, pauses and the time between fights too

typedef struct {
    SquadSlot slot[SQUAD_SLOTS];
    SquadRecent recent[SQUAD_RECENT];   // the last orders carried out, the newest first; age since they were queued
    uint8_t weapon[2];                  // ranged, melee: the types worn, 0 unknown
    uint8_t me;                         // index into mates
    int8_t revive;                      // a downed ally (mate) while the game would have the member revive one (with several down maybe not the same), -1 none
    uint8_t hold_tag, walk_tag, steer_tag;   // the orders a hold on a foe, a walk to an art's reach and a longer way in belong to; 0 none
    int8_t hold_foe;                    // the foe it is kept on (index into foes), -1 none
} SquadSelf;

// ORDER_ART names one or more palette slots: the first of them, in palette order, that can go off now is used. When only reach is in the way,
// the member walks in for it, and the orders below wait. ORDER_REVIVE helps up the ally
// the game would have it revive, ORDER_OVERDRIVE enters Overdrive or renews a running one: 3000 TP each. ORDER_HOLD keeps the member on foe (-1: nothing), ORDER_STAND
// takes it ahead of time to the side its slots' art wants while that recharges; both go on to the next order. ORDER_ATTACK: auto-attacks only.
// ORDER_GAME: the game's own AI acts, ORDER_GAME_NO_TP without arts that cost TP. Each of these three ends the list.
// An order of a kind or for a part this game doesn't know is passed over, as is one that can't be carried out.
enum { ORDER_NONE, ORDER_ART, ORDER_REVIVE, ORDER_HOLD, ORDER_ATTACK, ORDER_GAME, ORDER_GAME_NO_TP, ORDER_STAND, ORDER_OVERDRIVE };
enum { ORDER_PART_AUTO, ORDER_PART_BODY, ORDER_PART_BREAK };   // where hits land: the game's choice, the body, the part SquadFoe.part is about
typedef struct {
    uint8_t tag;    // the chooser's own number, 1..255: it comes back in recent, hold_tag, walk_tag and steer_tag
    uint8_t kind;
    int8_t foe;     // -1: the member's own target, whichever it is. An index into foes: that one, which the member is then kept on
                    // (ORDER_STAND: only while it is the target; ORDER_REVIVE and ORDER_OVERDRIVE don't look at it; the foe of an art
                    // that waits for its side goes before that of an order below it)
    uint8_t slots;  // ORDER_ART, ORDER_STAND: a bit per palette slot
    uint8_t part;   // ORDER_PART_*, while this order is the one carried out (never ORDER_HOLD or ORDER_STAND)
    uint8_t zero[3];
} SquadOrder;

// n 0: nothing to do now, and the game's own arts are held back. part: where hits land when no order is carried out. uses: a bit per palette
// slot whose art the mod uses for this member at all, now or later: with arts for the back and for the side among them it stands near the
// line between the two. mine: MINE_*, what else the mod decides for this member, so that the game's own is held back; ORDER_GAME and ORDER_GAME_NO_TP let it revive again.
// A zero field that isn't 0 is for a later game: here such an order is passed over, and an answer with one in its own counts as a pass, as do values
// this game doesn't know in part or mine. A mod may leave off the orders after the last it gives (answer_block with a shorter length).
enum { MINE_REVIVE = 1, MINE_OVERDRIVE = 2 /* following the leader into Overdrive; the player's command always counts */ };
typedef struct { uint8_t n, part, uses, mine, zero[4]; SquadOrder order[SQUAD_ORDERS]; } SquadAnswer;

_Static_assert(sizeof(SquadMate) == 20 && sizeof(SquadFoe) == 36 && sizeof(SquadFight) == 660, "the fight block's layout");
_Static_assert(sizeof(SquadSlot) == 12 && sizeof(SquadSelf) == 136 && sizeof(SquadAnswer) == 328, "the other blocks' layouts");
