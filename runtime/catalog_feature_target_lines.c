// Target Lines' code (target_lines.c) for the list of mods. The mod is its folder (docs/mod-folders.md): card, page, switch and
// choice come from there. This only says whether the code can run on this game build, which the folder can't know.
#include "mod_catalog_features.h"
#include "target_lines.h"

#include <stdio.h>

static int target_lines_health(char *why, size_t cap) {
    if (rt_target_lines_available()) return CAT_HEALTH_OK;
    snprintf(why, cap, "%s", menu_text(UI_MENU_NEEDS_GAME_200));
    return CAT_HEALTH_BLOCKED;
}

CAT_FEATURE(target_lines) {
    static const CatFeature f = {.id = "target-lines", .health = target_lines_health};
    cat_feature_register(&f);
}
