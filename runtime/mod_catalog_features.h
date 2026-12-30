// What the code of our own mods knows and their folders can't say: whether it can run on this game build. A mod of ours is its
// folder in mods/ (its card, page and switch, docs/mod-folders.md); the list of mods (mod_catalog_source.c) adds this health to
// the folder's row.
//
// Each declares itself in a file of its own with CAT_FEATURE(name) { ... } (a start-up constructor), so no shared list changes
// when one is added. Declarations are const data; nothing here runs per frame.
#pragma once
#include <stddef.h>

#include "mod_catalog.h"
#include "ui_text.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CAT_FEATURES_MAX 64

typedef struct {
    const char *id;   // the mod's id
    // A reason for the row when the code can't run ("Needs game version 2.0.0."), written into why (at most CAT_LINE); returns
    // CAT_HEALTH_*. Called when rows are built, never per frame.
    int (*health)(char *why, size_t cap);
} CatFeature;

void cat_feature_register(const CatFeature *f);   // at start-up only (CAT_FEATURE does it)
const CatFeature *cat_feature_find(const char *id);

// CAT_FEATURE(target_lines) { static const CatFeature f = {...}; cat_feature_register(&f); }
#define CAT_FEATURE(name) \
    static void cat_feature_##name(void) __attribute__((constructor)); \
    static void cat_feature_##name(void)

#ifdef __cplusplus
}
#endif
