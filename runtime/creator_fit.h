// The player's own fit of a hairstyle: a size, a shift and a tilt per base face and hairstyle, kept in
// <profile>/creator-fit.txt (docs/character-creator.md, "The player's own values"). runtime/avatar_hair.c applies them.
// Built in every build; only builds lifted with gen.py --avatar-hair-hook ask for values, and the file is first read then.
#pragma once
#include <stdint.h>

// size in percent of the hairstyle's own; x, y and z in millimetres to the avatar's left, up and forward; tilt in degrees,
// forward positive. The limits hold for a line of the file and for creator_fit_put.
typedef struct { int16_t size, x, y, z, tilt; } CreatorFit;
#define CREATOR_FIT_SIZE_MIN 50
#define CREATOR_FIT_SIZE_MAX 150
#define CREATOR_FIT_SHIFT_MAX 100
#define CREATOR_FIT_TILT_MAX 50
#define CREATOR_FIT_FACES 14   // base faces 0 to 13

// The values of the hairstyle item (its ResourceID) on the base face: 1 with them in *out, 0 when it has none (*out is then
// the unchanged hairstyle: 100, 0, 0, 0, 0).
int creator_fit_get(uint32_t face, uint32_t item, CreatorFit *out);
// Keeps v for it; the unchanged hairstyle's values remove its line. 0 when v, the face or the item is outside the limits.
int creator_fit_put(uint32_t face, uint32_t item, CreatorFit v);
// Goes up with every change of a value (and once when the file is read with lines in it): one atomic load.
uint32_t creator_fit_changes(void);
// Each present (runtime/boot.c rt_frame_presented): writes the file once nothing changed for a second. One atomic load
// while the file is up to date.
void creator_fit_present(void);
// The game exits: the file is written if it is not up to date.
void creator_fit_flush(void);
