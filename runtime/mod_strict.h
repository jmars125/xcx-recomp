// Only names for what a mod adds (runtime/mod_strict.c; docs/mod-ids.md): a mod with a mod.json that gives a new thing of
// its own a number, or ships a file that can only hold one, is left out whole.
#pragma once
#include <stddef.h>

// Looks at the mod in folder (its name in the mods folder): 0 nothing numbered, or no mod.json (an older mod: its rows
// are the data table merge's to tell of), 1 a number, with the file, the number and what to write instead in why
// ("mod.json: ...", "romfs/bdat/common/X.json: ..."; "(and N more)" when other files have one too). Reads the mod's data
// files, and the game's tables when a number needs them, so romfs_mods.c asks once per mod at each rebuild of its map
// and keeps the answer. *later (may be NULL) is set to 1 when the game's tables were needed and can't be read yet
// (before the game has mounted its files): ask again then.
int mod_strict_refused(const char *folder, char *why, size_t cap, int *later);
