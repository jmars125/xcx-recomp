// Collision for game models placed by reference (docs/map-mods.md, "Game models by reference"): a placed copy of a
// prop gets the game's own collision of that prop, copied from the region collision file that holds it into the
// sea-wide one (ma00a_grd, loaded everywhere). Built from the player's own files while the game runs: the mod carries
// no collision data.
#pragma once
#include <stddef.h>
#include <stdint.h>

// A collision file's tagfile, as runtime/map_overlay.c coli_view finds its parts.
typedef struct {
    const uint8_t *data;          // the DATA section's bytes
    uint64_t data_n;
    const uint8_t *items;         // ITEM: 12 bytes an item (type | flags << 24, data offset, count)
    uint32_t nitems;
    const uint64_t *fields;       // the pointer fields: data offset << 32 | patch type, in order
    uint64_t nfields;
    const uint8_t *type;          // the TYPE section, its header included
    uint64_t type_n;
} MapColiFile;

// A placed copy whose collision is wanted.
typedef struct {
    int src;                      // the collision file its prop's collision is in (an index into the sources)
    uint32_t group, prop;         // the prop (with src, group and scale: placements that share compounds)
    float at[3], yaw, scale;      // where the copy stands and how it is turned and scaled (runtime/map_place.c)
    float from[3];                // the copied source instance's position
    float sphere[4];              // its bounds sphere: center xyz, radius
    const float *others;          // the bounds spheres of other props' instances at the same position
    int nothers;
} MapColiPlace;

// The source collision instances of each placement (runtime/map_place_coli.c, top comment), built into one set of
// bodies for the sea-wide file dst: a bodies file (runtime/map_overlay.c, "Collision", version 2, no changed game
// bodies) in *out (malloc'd; NULL with *out_n 0 when no placement has collision). bodies[k] (np entries): the bodies
// placement k got (0: no collision instance matched it). *meshes and *compounds: how many were copied and built.
// 1 when built; 0 with why set when a file isn't a layout this reads or a limit is passed; -1 out of memory.
int map_place_coli(const MapColiFile *src, int nsrc, const MapColiFile *dst, const MapColiPlace *pl, int np,
                   uint16_t *bodies, int *meshes, int *compounds, uint8_t **out, size_t *out_n, char *why,
                   size_t why_cap);

#define MAP_COLI_TARGET "ma00a_grd"   // the sea-wide collision file the bodies go into
#define MAP_COLI_MAX_BODIES 2048      // bodies, all placements of one mod together
#define MAP_COLI_MAX_INSTANCES 4096   // collision instances one placed prop's compound may hold
#define MAP_COLI_SRC_LIMIT 1e12   // a source instance's numbers past this (or not finite) leave it out
#define MAP_COLI_MAX_TAIL (64u << 20) // the copied meshes and built compounds of one mod
