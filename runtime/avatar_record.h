// The player's avatar record in the game data object and the avatar flags of a model controller, as the field hooks read
// them (runtime/avatar_hair.c, runtime/avatar_beard.c; docs/character-creator-beards.md, "The field").
#pragma once

#define GD_PLAYER_RECORD 0xf8   // the player's avatar record in the game data object (the creator's 0x94-byte layout)
// The record is the start of a character's data: the name (64 bytes and its u32 length), then the look, which is what
// the game copies from an Avatar Data slot into the record with the name (main+0x7739d8), then what changes in play (the
// level is the u16 at 0x7a, the EXP the u32 at 0x7c).
#define RECORD_LOOK 0x44        // the look: the face, hairstyle, sliders and colors
#define RECORD_LOOK_BYTES 0x34
#define RECORD_FACE 0x44        // u16 of the record: the base face's row of RSC_PcList
#define MALE_FACE_ROW 58        // rows 58 to 64 are the male base faces 0 to 6, rows 65 to 71 the female ones
#define FEMALE_FACE_ROW 65
#define BASE_FACES 7
#define FIELD_READ_GAP 30       // ticks between two reads of the player's record
#define CTL_FLAGS 0x2bc         // u32 of the model controller: & AVATAR_MASK is AVATAR_MALE or AVATAR_FEMALE on an avatar
// The player's own controller reads AVATAR_MALE with a female body too, so for the player the flags do not give the
// gender. A female companion (Elma) reads AVATAR_FEMALE.
#define AVATAR_MASK 0x1c
#define AVATAR_MALE 0xc
#define AVATAR_FEMALE 0x14
