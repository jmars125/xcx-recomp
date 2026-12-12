// Game models placed by reference (docs/map-mods.md, "Game models by reference"): a map mod names a prop of a prop group
// and where it stands; the overlay (runtime/map_overlay.c) adds the instances to that group's chunk, built from the
// player's own map data while the game runs. The mod carries no model data.
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t prop;      // a prop of the group's prop list
    float pos[3];       // where its origin goes (or its lowest point, with base)
    float yaw;          // degrees, turned about +y (the same sense as the game's camera yaw: 90 = toward +x)
    float scale;        // uniform
    uint8_t base;       // pos[1] is the height of the model's lowest point, not of its origin
} MapPlace;

// Why a placement was left out (left[k] of map_place_group; 0 = placed). Each text takes the prop number (%u).
enum { MAP_PLACE_NO_INSTANCE = 1, MAP_PLACE_OUT_OF_RANGE, MAP_PLACE_LOD_OUTSIDE, MAP_PLACE_MODEL_OUTSIDE,
       MAP_PLACE_SOURCE_NUMBERS };
const char *map_place_left_why(int code);

// A prop group chunk (unpacked) holding only the placements, for an added group entry of their own: the source
// chunk's models, materials and shaders as they are, and in place of its instances, render tree and stream boxes,
// for each placement a copy of the group's first instance of that prop (turned, scaled, moved), a render leaf with
// the draw distance of the source's leaf (times the scale squared), and a twin at the new spot of every stream box
// that holds the source instance (so the model's vertex data and textures stream there, near and far LODs alike).
// The leaves are gathered under a few top-level nodes. A placement that can't be made (its prop has no instance in
// the group, a number out of range) is left out on its own: left[k] (np bytes) says why, 0 for the placed ones.
// *out (malloc'd) is the new chunk; lo/hi the placed instances' bounds (for the header's group box; +-INFINITY when
// none is placed, a group that draws nothing). 1 when built; 0 with why set when the chunk isn't a layout this
// reads; -1 when out of memory.
int map_place_group(const uint8_t *chunk, size_t n, const MapPlace *pl, int np, uint8_t *left, uint8_t **out,
                    size_t *out_n, float lo[3], float hi[3], char *why, size_t why_cap);

// The spot two instances share when their positions are this close (meters): a prop group places several props at one
// origin (their models are parts of one thing), and a prop's collision instances sit at its instance's position.
#define MAP_PLACE_SAME_SPOT 0.05

// Where placement p's copy goes and what it copies, for its collision (runtime/map_place_coli.c): the copy's position
// as map_place_group stores it, the prop's first instance in the group (the one copied): its position and bounds
// sphere (center xyz, radius), and the bounds spheres of the group's instances of other props at that position
// (others, malloc'd, 4 floats each). 1 found; 0 when the prop has no instance (or the chunk isn't one this reads);
// -1 out of memory. Call it for a placement map_place_group made.
typedef struct {
    float at[3], from[3], sphere[4];
    float *others;
    int nothers;
} MapPlaceSource;
int map_place_source(const uint8_t *chunk, size_t n, const MapPlace *p, MapPlaceSource *s);
