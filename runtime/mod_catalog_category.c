// The categories a mod's card can name (mod_catalog.h): their ids, and back.
#include "mod_catalog.h"

#include <string.h>

static const char *const kCategoryIds[CAT_CATEGORY_COUNT] = {
    "other", "battle", "exploration", "story", "characters", "gear", "visuals", "audio", "interface", "quality-of-life",
    "cheats", "online", "classic",
};

const char *cat_category_id(CatCategory c) {
    return (unsigned)c < CAT_CATEGORY_COUNT ? kCategoryIds[c] : kCategoryIds[0];
}

CatCategory cat_category_of(const char *id) {
    for (int i = 1; id && i < CAT_CATEGORY_COUNT; i++)
        if (!strcmp(kCategoryIds[i], id)) return (CatCategory)i;
    // two more names for categories above
    if (id && !strcmp(id, "progress")) return CAT_CATEGORY_STORY;
    if (id && !strcmp(id, "content")) return CAT_CATEGORY_EXPLORATION;
    return CAT_CATEGORY_OTHER;
}
