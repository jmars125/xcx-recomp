// The pictures on the character creator's Mustache and Beard grids: one square picture per face and style (the lower half
// of the face wearing the style, seen the way the game's own grid icons see it), kept in the profile folder as
// <profile>/facial-hair-icons.bin. The file is made on the player's machine from pictures of their own game (the tools
// repository's scenarios/facial_hair_icons.py), never shipped. Without it the game's icon stays on every item.
//
// File: "XFIC", u32 tile (pixel side of one picture), u32 cols, u32 rows, then rows * tile lines of cols * tile RGBA pixels
// (sRGB, 8 bits). Row r is face r (0 to 6); column c is Mustache style c + 1 for c < 4, Beard style c - 3 for c >= 4.
#pragma once
#include <stdint.h>
#include "ui/menu.h"

#ifdef __cplusplus
extern "C" {
#endif

// The picture of style (1 up) of the Mustache (kind 0) or Beard (kind 1) list on face 0 to 6: the texture id to draw it with
// (ImTextureID) and its corners in the texture (uv = left, top, right, bottom). 0 when there is no file or no such
// picture (the caller draws nothing and the game's icon shows). Uploads the file on the first call.
int beard_icon_get(const MenuTarget *t, int face, int kind, int style, uint64_t *tex, float uv[4]);

// The texture goes with the ImGui Vulkan backend (it is made again on demand).
void beard_icons_release(void);

#ifdef __cplusplus
}
#endif
