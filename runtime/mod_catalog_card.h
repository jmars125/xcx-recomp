// Reads what a mod's own files say about it (mod.json, mod.ini) into a CatRow (mod_catalog_card.c). Plain C, no files
// opened: the caller hands in the text.
#pragma once
#include "mod_catalog.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// One line about something a card gave that was dropped (a bad path, an unknown category...), for the log.
typedef void (*CatWarn)(void *ctx, const char *what);
// A plain card for mod id: name = id, category Other, the drawn pattern's hue and motif from the id, scope all saves,
// co-op unknown, applies live. Every row starts with it.
void cat_card_defaults(CatRow *r, const char *id);
// Reads a mod.json into r: the "card" block (its "text" in lang, English per string where lang has none; a
// name there goes over r->name, the one before it into r->name_en), "scope", "coop", "applies", "depends", "conflicts" and
// "name", and "version" where r has none of its own yet (r->version ""). Bad values are dropped with one warn line each,
// never the row. 1 read; 0 not JSON (or not an object), r unchanged. warn may be NULL. One caller at a time.
int cat_card_json(CatRow *r, const char *json, size_t n, const char *lang, CatWarn warn, void *ctx);
// A Lua mod's mod.ini: "name", "version" and "coop" where r has none of its own yet, "requires=a,b" as depends on any
// version. What is dropped gets a line, as above.
void cat_card_ini(CatRow *r, const char *ini, size_t n, CatWarn warn, void *ctx);
// A card picture path (mod_catalog_paths.c): inside the mod's folder, [a-z0-9_./-], no "..", no leading '/', no name
// Windows keeps for a device, .png or .jpg.
int cat_card_path_ok(const char *path);
// A card link: https://, at most 256 bytes, no space and nothing text_clean.h would take out.
int cat_card_link_ok(const char *url);

#ifdef __cplusplus
}
#endif
