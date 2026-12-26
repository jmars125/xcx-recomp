// The player's own size, position and tilt of a mustache and a beard, on the player's avatar in the creator and in the field
// (docs/character-creator-beards.md, "The player's own values"). Built in every build; only builds lifted with
// gen.py --avatar-hair-hook call it, and it does nothing until a style that is worn has values (runtime/creator_fit.h).
#pragma once
#include <stdint.h>
#include "cpu.h"

// The game's thread, from the facial-hair loop of a model (runtime/avatar_beard.c): the model of controller ctl, with the head
// of the male base face, draws Mustache style[0] and Beard style[1] of the head mod (0 none) from now on.
void avatar_beard_fit_dressed(uint64_t ctl, uint32_t face, const uint32_t style[2]);
// Each present (runtime/boot.c rt_frame_presented): looks up the head skins of those models while a style on them has values,
// and works the values out again after a change. A few loads while none has.
void avatar_beard_fit_present(void);

// How many of those heads have a style to move: the bind hook asks avatar_beard_fit_ibind only while it is not 0. Atomic.
extern uint32_t avatar_beard_fit_heads;
// One bone of a skin in the palette builder (runtime/avatar_hair.c avatar_hair_ibind; any thread), its inverse bind in v2, v3,
// v4, v6: a bone that carries a style with values gets them. 1 when the skin is one of those heads.
int avatar_beard_fit_ibind(Cpu *c, uint64_t skin, uint32_t bone);
