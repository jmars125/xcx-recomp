// The character creator's category list with room for 8 rows, made from the game's own layout (runtime/creator_layout.c).
#pragma once
#include <stddef.h>
#include <stdint.h>

#define CREATOR_LAYOUT_KEY "ui/image/10020_avatarmake_parts04.wilay"   // the list's layout, as romfs_mods.c keys paths

// At the game's RomFS opens (runtime/fs_host.c): for the list's layout ("rom:/ui/..." or the archive's key) when the
// copy with the 8th row pane and the lay06 and lay07 labels added was made this run and no enabled mod has the file,
// the copy's host path in out (out NULL: only whether there is one) and 1; else 0. The copy is made at the first
// archive lookup of the file while the 8-row list is wanted (romfs_mods.c's claims, creator_layout_want and
// creator_layout_want_when).
int creator_layout_file(const char *file, char *out, size_t cap);

// Serve the 8-row layout from the next load of the list's file on (on = 1) or not (0). Off by default; a test run turns
// it on with XCX_TEST_CREATOR_LAYOUT=1 (main.c). The game reads the file when the creator opens, so a change applies
// from then.
void creator_layout_want(int on);
// Serve it while asked() says so: it is asked each time the game looks the list's file up, on that thread.
void creator_layout_want_when(int (*asked)(void));

// The edit itself, on a copy of a LAGP layout: a new buffer and its size, or NULL with the reason in why.
uint8_t *creator_layout_edit(const uint8_t *data, size_t n, size_t *out_n, const char **why);
