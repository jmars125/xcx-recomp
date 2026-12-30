// The player's own fit of a hairstyle, a mustache or a beard: a size, a shift and a tilt per base face and style, kept in
// <profile>/creator-fit.txt (docs/character-creator.md, "The player's own values"). runtime/avatar_hair.c applies those of
// a hairstyle, runtime/avatar_beard_fit.c those of facial hair.
// Only the 2.0.0 game's hooks ask for values, and the file is first read then.
#pragma once
#include <stdint.h>

// size in percent of the style's own; x, y and z in millimetres to the avatar's left, up and forward; tilt in degrees,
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
// The same for a style of facial hair on a male face (0 to 6): style 1 and up of the head mod's Mustache (beard 0) or Beard
// (beard 1) list. styles is the mod's hash of its style list (avatar_beard_installed), since another list has another
// style at that number: values made from one list are kept, and are not found, under another.
int creator_fit_get_facial(uint32_t face, int beard, uint32_t style, uint64_t styles, CreatorFit *out);
int creator_fit_put_facial(uint32_t face, int beard, uint32_t style, uint64_t styles, CreatorFit v);
// Whether any hairstyle, not facial hair, has values: one atomic load, but for the first call, which may read the file.
int creator_fit_any(void);
// Goes up with every change of a value (and once when the file is read with lines in it): one atomic load.
uint32_t creator_fit_changes(void);
// Each present (runtime/boot.c rt_frame_presented): writes the file once nothing changed for a second. One atomic load
// while the file is up to date.
void creator_fit_present(void);
// The game exits: the file is written if it is not up to date.
void creator_fit_flush(void);
