// The neutral squad AI hooks (runtime/squad_ai.c, sites in recomp/squad_ai.py), owned by no feature. A feature or the
// mods' choices (squad_choice.h) that steers the party members' AI follows them in C: the battle step of each
// fighter (the tick), the engine's action queue (a follower may drop the script's request), the scripts' picks of a target
// (a follower may keep the one there is) and the part of it that is aimed at. With no follower on, each hook is one load and
// a return. XCX DE 2.0.0 only.
//
// All of it runs on the game thread inside the game's own call. The service keeps the Cpu's registers (x0..x30,
// v0..v7) around each follower, so a follower may call game code (rt_call) freely, but for part, which gets no Cpu.
#pragma once
#include "squad_choice.h"
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

struct Cpu;

enum { SQUAD_ON_FOOT = 2, SQUAD_SKELL = 4 };   // the actor's kind byte (+0xb4); 5 is a foe

// A party member's AI as the hooks see it: the AI object, its actor, the character (DEF_PcList row, the avatar 0, SQUAD_HIRED to
// + 2 the hired, SQUAD_OTHER who came with another player; a Skell's actor holds its frame row there instead, so check kind), the party position (0 the leader), and whether it
// is the character the player controls (its AI is held; the player's input wins).
typedef struct {
    uint64_t ai, actor;
    uint16_t row;
    uint8_t pos, kind, fighting, controlled;
} SquadMember;

enum { SQUAD_ACT_ART = 213, SQUAD_ACT_OVERDRIVE = 184, SQUAD_ACT_REVIVE = 188 /* the ally SQUAD_AI_RESCUE names; 3000 TP */ };

// Who an actor of the party is, as SquadMember.row. A hired avatar's own number is the avatar's, 0, and who came with another
// player has the numbers of their save: the record of the place in the party tells. squad_ai_hired: that record (its first 0x348 bytes are laid out as the save's characters), 0 for anyone else and in a Skell.
uint16_t squad_ai_row(uint64_t actor);
uint64_t squad_ai_hired(uint64_t actor);

typedef struct {
    // The tick: every frame per fighter while its squad script runs. m is NULL for a fighter that is no party member
    // (a foe) or whose actor can't be read.
    void (*tick)(struct Cpu *c, const SquadMember *m);
    // The queue: act and its first argument (213: the palette slot), from the script or by a call of our own code. 1 = drop the
    // call (the first follower that says so wins; the rest are not asked).
    int (*reserve)(struct Cpu *c, const SquadMember *m, int act, uint32_t arg);
    // The member's script picks a target. 1 = it stays as it is: the script is told that one was found.
    int (*retarget)(struct Cpu *c, const SquadMember *m);
    // The part of its target an actor's hits land on (0 the body) is set, about every frame: the part it is to be. Plain reads only.
    uint32_t (*part)(uint64_t actor, uint32_t part);
} SquadFollower;

enum { SQUAD_FOLLOWERS = 8 };
// Registers a follower (at boot, before the world loads). Its id, or -1 when full. A follower starts off.
int squad_ai_follow(const SquadFollower *f);
// Turns a follower's hooks on or off; any thread. The hooks ask one load: whether any follower is on.
void squad_ai_active(int id, int on);

// ---- What followers read and do through the game (the game thread, inside a hook)
uint64_t squad_ai_actor(uint32_t handle);   // an actor by its handle; 0 gone. Plain reads, any thread.
uint64_t squad_ai_controlled(void);         // the actor the player controls (on foot or the Skell piloted), 0 none
int squad_ai_fighting(uint64_t actor);      // its fight flag (+0xb6 bit 5)
// Game calls (they change the Cpu's registers, which the service puts back after the follower):
// The art (BTL_ArtsList row) in each palette slot, 0 none, and the game's reasons against firing it (below).
void squad_ai_palette(struct Cpu *c, uint64_t actor, int art[SQUAD_SLOTS], uint32_t objections[SQUAD_SLOTS]);
int squad_ai_down(struct Cpu *c, uint64_t actor);                     // knocked out
int squad_ai_overdrive_ready(struct Cpu *c, uint64_t actor);          // the game would let it enter Overdrive now
int squad_ai_stands(struct Cpu *c, uint32_t foe);                     // a foe in the fight and on its feet
int squad_ai_set_target(struct Cpu *c, uint64_t actor, uint32_t foe); // onto a foe that stands; 1 when it took
void squad_ai_queue(struct Cpu *c, uint64_t ai, int act, uint32_t a2, uint32_t a3, uint32_t a4);   // the engine's queue
int squad_ai_recast(uint64_t actor, int art);   // the art's recharge record: 1 charged, 0 recharging, -1 none (plain)
// What an art is (BTL_ArtsList SoulCode, Atr, Buff, TP cost): 1 with *out; 0 no such art or the world not up. Any thread.
typedef struct { uint8_t soul, element; uint16_t buff, tp; } SquadArtInfo;
int squad_ai_art_info(int art, SquadArtInfo *out);
// The weapon types (BTL_ArtsList WpnType; ranged, melee) of two WPN_PcList rows, the class's own where one can't be read, 0 unknown.
// Read from the tables the game holds.
void squad_ai_weapon_types(const int wpn_row[2], int cls, int out[2]);

// The arts holder's check (vtable +0x90, main+0x24c600) returns the game's reasons against an art as bits
// (SQUAD_NO_SLOT and on, squad_choice.h); 0 = it can fire.

// The queued action of an AI object (what its next act will be) and its current act.
enum { SQUAD_AI_ACT = 0x10, SQUAD_AI_ACT_SLOT = 0x94, SQUAD_AI_QUEUED = 0x14, SQUAD_AI_QUEUED_SLOT = 0x18,
       SQUAD_AI_ORDERS = 0x234 /* the leader's battle commands, u16 bits */, SQUAD_ORDER_FOCUS = 2,
       SQUAD_AI_RESCUE = 0x240 /* the downed ally it would revive (GetRescueID): s32, -1 none */ };

#ifdef __cplusplus
}
#endif
