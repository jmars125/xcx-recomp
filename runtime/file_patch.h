// File patches: a mod changes a file of the game's archive without shipping it (runtime/file_patch.c,
// docs/file-patches.md). A patch holds only where the game's bytes go and the mod's own bytes.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define FILE_PATCH_EXT ".xpatch"

// The patched file made from patch (its bytes) and the game's copy src: a new buffer and its size in *out_n, or NULL
// with the reason in why (the patch is damaged, or made from another copy of the file).
uint8_t *file_patch_apply(const uint8_t *patch, size_t patch_n, const uint8_t *src, size_t src_n, size_t *out_n,
                          char *why, size_t cap);

// For runtime/romfs_mods.c: the file served for key (a file of the game's archive) from the mod patch at host path
// patch_host (mod: its id, for the log; lower: how many lower mods' patches of it are left out), written to
// <profile>/file-patches/ (kept from an earlier start when it is still right) and its path copied to out. 0 when
// nothing can be served (the caller then serves the whole copy below the patch, or the game reads its own); the reason
// is logged. Built once per key and patch in a
// start, without holding up other threads' opens.
int file_patch_serve(const char *key, const char *patch_host, const char *mod, int lower, char *out, size_t cap);

// Forgets what was served, for romfs_mods.c's rebuild (the list changed or a mod was updated in place): the next open of
// each file looks at its patch again.
void file_patch_forget(void);
