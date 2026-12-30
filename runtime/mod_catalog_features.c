// The registry of what the code of our own mods says about itself (mod_catalog_features.h). The declarations live in each
// one's own catalog_feature_<name>.c.
#include "mod_catalog_features.h"

#include <string.h>

static const CatFeature *g_cat_features[CAT_FEATURES_MAX];
static int g_cat_feature_count;

void cat_feature_register(const CatFeature *f) {
    if (!f || !f->id || !f->health || g_cat_feature_count >= CAT_FEATURES_MAX || cat_feature_find(f->id)) return;
    g_cat_features[g_cat_feature_count++] = f;
}

const CatFeature *cat_feature_find(const char *id) {
    for (int i = 0; id && i < g_cat_feature_count; i++)
        if (!strcmp(g_cat_features[i]->id, id)) return g_cat_features[i];
    return 0;
}
