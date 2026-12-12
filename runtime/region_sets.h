// A mod region's own set of field objects: collection points, treasure boxes, sounds and locations (runtime/region_sets.c,
// docs/regions.md "Region sets"; the hooked sites are in recomp/regions.py).
#pragma once
#include "cpu.h"
#include <stddef.h>
#include <stdint.h>

// Region id (1..255) belongs to set `set`: the number its mod picked (its FLD_RegionSet<id>; name NULL), or the one the
// set its mod.json names was given (name: that name, for the log). Once a boot, in id order.
void region_set_add(uint32_t id, uint32_t set, const char *name);
// After the last region_set_add: from here on the functions below answer for the sets, and the placement merge has an
// empty base for the sets' files (region_sets_gimk_base).
void region_sets_publish(void);
// For bdat_merge_add_gimk_base: the empty base of gimmick/<set>/arrangement_<kind>.gimk for a set a region names and
// one of the kinds a set holds (no game copy exists), so a mod's JSON records alone make the file. NULL for any other
// key.
uint8_t *region_sets_gimk_base(const char *key, size_t *n);
// The region whose row and objects stand for region id: the first one added with the same set; id itself without a set.
uint32_t region_set_of(uint32_t id);

// At the field object manager's region change (x1 = the new region), and right after the field object code's calls of
// the current region's getter (x0 = the current region): a region that shares a set counts as the set's first region.
void region_set_enter(Cpu *c);
void region_set_current(Cpu *c);
// Right after the field object code looked up the row of an object's region (x0 = the row or 0): that set's own row.
void region_set_found(Cpu *c, uint64_t region);
// The two functions that load and free a set compare the table's rows with the region id one after the other. The id
// they read from a row: the wanted one when that region has a set of its own (the first row then matches), and the
// base the row's address is made from: that set's row.
uint64_t region_set_id(uint64_t want, uint64_t row_id);
uint64_t region_set_row(uint64_t want, uint64_t base);
// The same base where a set is about to be loaded: names the files the enabled mods have now, unless it is loaded.
uint64_t region_set_load(uint64_t mgr, uint64_t want, uint64_t base);
