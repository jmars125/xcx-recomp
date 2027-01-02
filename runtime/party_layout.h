// The main menu's list layout with room for a tenth sub-list row (runtime/party_layout.c).
#pragma once
#include <stddef.h>
#include <stdint.h>

#define PARTY_LAYOUT_KEY "ui/image/03010_mainmenu.wilay"   // the layout, as romfs_mods.c keys paths

// At boot: from now on the game gets the copy with the tenth row when it loads the main menu's layout, unless an
// enabled mod has the file.
void party_layout_init(void);

// At the game's RomFS opens (runtime/fs_host.c), as creator_layout_file: the copy's host path in out (NULL: only
// whether there is one) and 1 when the path is the layout, the copy was made this run and no mod has the file; else 0.
int party_layout_file(const char *file, char *out, size_t cap);

// Any thread: 1 when the copy was made this run. The menu has a tenth row then, whatever mods are on by now.
int party_layout_made(void);

// 1 when this run has no copy only because no mod wanted the row at its start: the next start makes one.
int party_layout_next_start(void);

// The edit itself: a new buffer and its size, or NULL with the reason in why.
uint8_t *party_layout_edit(const uint8_t *data, size_t n, size_t *out_n, const char **why);
