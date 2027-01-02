// Mods that decide (runtime/mod_choice.c): "decide": "decide.wasm" and "requires": ["mod-choices"] in mod.json (docs/mod-choices.md). A part of
// the game that has a choice to give away asks a question of a kind: blocks of bytes in, one block out. The mods that are on are asked in load
// order, and the first that does not pass has decided. The module is asked where the game stands, on its own thread, keeps nothing between two
// questions and has a limit of steps, so an answer is there at once or not at all. One that breaks is out until a save loads.
#pragma once
#include "wasm_mod.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { MOD_CHOICE_MAX = 16 /* mods that decide at once */, MOD_CHOICE_STEPS = 10000 /* a question's */,
       MOD_CHOICE_WINDOW = 40000 /* all questions of a kind in 16 ms: a frame's */ };
enum { MOD_CHOICE_SQUAD, MOD_CHOICE_PLAYER, MOD_CHOICE_KINDS };   // the kinds, by the function a module exports for each: choose_squad, choose_player

// The overlay's thread, once a frame: the enabled mods' modules, read again when the mods change, and what the log is told of them.
void mod_choice_update(void);

// The thread the question arises on. Who decided, 1 to 255 (another number when its module was loaded again), with q->answer filled and q->n
// its bytes; 0 nobody did; -1 nobody could be asked just now (too much asked in this frame): what was decided before stays.
// to, when there is one, is told each mod's number before that mod is asked, to put into the blocks what only that one is to see.
int mod_choice_ask(int kind, WasmQuestion *q, void (*to)(int who, void *arg), void *arg);

// Told when somebody decides on this kind (1), nobody any more (0), and when one of several is gone (1 again): what a mod's answer still holds
// is to be let go. Any thread; before the first mod_choice_update.
void mod_choice_listen(int kind, void (*changed)(int any));
#ifdef __cplusplus
}
#endif
