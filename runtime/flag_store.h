// The game's flag store and the game data fields next to it, as runtime/dev_state.c (which writes them) and
// runtime/state_log.c (which logs them) read them: one place for the 2.0.0 game's addresses (build EC4ED46BBC4A9EBB).
// The store's layout, its get and set functions and what its values mean are described in dev_state.c's header.
#pragma once

#define STORE_PTR 0x1F94DF8u     // main + this: [[[it] + 8]] is the flag store
#define STORE_SIZE 0x7800u       // the 32-bit array's length is not known; 1024 values are kept to
#define GAME_DATA 0x1DC1408u     // main + this: the game data object's pointer
#define GAME_DATA_SIZE 0xB0000u  // the object's bytes that can be read (the page after them is not mapped)
#define ACCEPTED 0x95728u        // game data + this: u16 mission ids in the order accepted, the mission log's list
#define ACCEPTED_MAX 4000u
#define ACCEPTED_COUNT 0x97668u  // game data + this: u32, the list's length
#define LOAD_WORDS 64            // words changed in one look: a save loaded, not play

// { width in bits, offset in the store, values } per array; each value packed into 32-bit words from the array's start
#define FLAG_REGIONS                                                                                                   \
    {{1, 0x0, 0x10000}, {2, 0x2000, 0x2000}, {4, 0x2800, 0x2000}, {8, 0x3800, 0x2000}, {16, 0x5800, 0x800},           \
     {32, 0x6800, 0x400}}
