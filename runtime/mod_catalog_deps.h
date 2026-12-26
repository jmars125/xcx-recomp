// What mods need of each other (mod_catalog_deps.c, mod_catalog_version.c): version ranges, the state of every depends /
// conflicts entry, and the health that follows from them. Plain C.
#pragma once
#include "mod_catalog.h"

#ifdef __cplusplus
extern "C" {
#endif

// A version "x.y.z" as three numbers; a missing part is 0 ("2" is 2.0.0). 1 when s is one to three dot-separated
// numbers of at most 9 digits each (spaces around it allowed), else 0 with v zeroed.
int cat_version_parse(const char *s, unsigned v[3]);

// Does version satisfy range? Conditions joined by ',' must all hold: "1.2.0" (exact), ">=1.2", ">1.2", "<=1.2",
// "<2", "1.x" / "1.2.x" (that major / minor), "^1.2" (>=1.2 and below the next major; below 1.0,
// "^0.3" stays within 0.3). Empty or NULL: any version.
// Returns 1 yes, 0 no, -1 when the range cannot be read. A version that cannot be read ("1.2.0-beta", "") satisfies only
// the empty range.
int cat_version_matches(const char *version, const char *range);

// range in words for the player, in the menu language: ">=1.0" "1.0 or later", ">1" "newer than 1", "<=2" "2 or
// earlier", "<2.0" "before 2.0", "^1.2" "1.2 or later, before 2.0" ("^0.3": before 0.4), ">=1.0, <2.0" "1.0 or
// later, before 2.0", ">=1, <=2" "1 to 2", "1.x" "any 1.x", "1.0" "1.0". Empty or NULL: "". A range with no plain
// words (unreadable, more than two conditions, ">1, <2") comes back as written.
void cat_range_words(const char *range, char *out, size_t cap);

// Call after building the rows, and again after anything that changes a row's "on": sets every
// needs[].state and conflicts[].state (and the entry's name) from the rows, and each row's health and health_why from
// its dependencies, on top of the health the row came with (kept in own_health / own_why, so calling again is safe).
// A version or range that can't be read leaves a need unmet and makes a conflict. Reasons are in the menu language. A
// freshly built row must have dep_applied = 0 (memset does it). At most CAT_MODS_MAX rows, one caller at a time.
void cat_deps_apply(CatRow *rows, int n);

#ifdef __cplusplus
}
#endif
