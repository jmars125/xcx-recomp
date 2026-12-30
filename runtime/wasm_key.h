// This PC's own key, with which the game signs the note of each library it makes of a mod's .wasm (wasm_build.c). A library whose note this PC
// did not sign is not loaded (wasm_lib.c), so a mods-built/ that came with a download does nothing: the game makes its own from the .wasm.
#pragma once
#include <stddef.h>

int wasm_key_make(void);   // 1 when there is a key, made now if need be; 0 when none can be kept
// The name of this PC's note of a module, <sha>-<which key>.<dll or so>.json; 0 when there is no key. sha: the SHA-256 of the .wasm. Users and
// PCs that share a game folder have a note each, and a library: they don't undo each other's at every start.
enum { WASM_NOTE_NAME = 100 };
int wasm_key_note(const char *sha, char name[WASM_NOTE_NAME]);
// Signs a note, which is JSON without its closing brace, and closes it: its new length, 0 when there is no key or no room.
size_t wasm_key_sign(const char sha[65], char *note, size_t cap);
int wasm_key_signed(const char *sha, const char *note, size_t n);   // whether this PC signed the note of this module
