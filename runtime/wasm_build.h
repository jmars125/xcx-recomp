// Makes the library of a mod's .wasm: the module is checked (wasm_check.h), wasm2c turns it into C, that gets its step limit, and Clang
// compiles it with our shim (wasm_kit.h). The game does it for its mods (wasm_make.h), and tools/wasm_mod/build_mod.py by hand (docs/wasm-mods.md).
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char clang[1300], wasm2c[1300], sysroot[1300];   // full paths; sysroot: Linux
    char id[80];        // which compiler this is: a library is named after it too
} WasmTools;

// One module, on the calling thread, into the folder out: <hash>.<dll or so> and a note that names it (wasm_key_note), with "library", "sha256" (the library's), "builder" (wasm_kit_hash) and "compiler", signed for this PC (wasm_key.h). 1 made, 0 with a sentence in why.
int wasm_build_one(const char *wasm, const char *out, const WasmTools *tools, char *why, size_t cap);
// The same for a module in memory. stop: asked while a tool runs, NULL never. WASM_BUILD_TOOLS when the fault is the tools', which would
// fail for any module.
enum { WASM_BUILD_TOOLS = -1 };
int wasm_build_bytes(const uint8_t *data, size_t n, const char *out, const WasmTools *tools, int (*stop)(void), char *why, size_t cap);
int wasm_build_takes(const uint8_t *data, size_t n, char *why, size_t cap);   // the check alone: 1, or 0 with the sentence in why
int wasm_build_room(const char *out);   // 0 when the disk of this folder has too little left for a build
void wasm_build_remove(const char *dir);   // a folder with all that is in it; links are removed, never followed
