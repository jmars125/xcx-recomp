// The character creator's category list with room for 8 rows, made from the game's own layout (runtime/creator_layout.c).
#pragma once
#include <stddef.h>
#include <stdint.h>

#define CREATOR_LAYOUT_KEY "ui/image/10020_avatarmake_parts04.wilay"   // the list's layout, as romfs_mods.c keys paths

// The layout file ui/image/10020_avatarmake_parts04.wilay with the 8th row pane and the lay06 and lay07 labels added:
// for key (lowercase, no leading '/', as romfs_mods.c makes keys), the host path of the copy served in its place,
// copied to out (may be NULL: only whether one is served). 0 for any other key, when the creator hooks were not lifted
// or the Modify row is off, before the RomFS is mounted, and when the copy can't be made (logged once).
int creator_layout_file(const char *key, const char *mount, char *out, size_t cap);

// The edit itself, on a copy of a LAGP layout: a new buffer and its size, or NULL with the reason in why.
uint8_t *creator_layout_edit(const uint8_t *data, size_t n, size_t *out_n, const char **why);
