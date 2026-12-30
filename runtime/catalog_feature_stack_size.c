// Bigger Item Stacks' code (stack_size.c) for the list of mods. The mod is its folder (docs/mod-folders.md): card, page and
// switch come from there. This only says whether the code can run on this game build, which the folder can't know.
#include "mod_catalog_features.h"
#include "stack_size.h"

#include <stdio.h>

static int stack_size_health(char *why, size_t cap) {
    if (rt_stack_size_available()) return CAT_HEALTH_OK;
    snprintf(why, cap, "%s", menu_text(UI_MENU_NEEDS_GAME_200));
    return CAT_HEALTH_BLOCKED;
}

CAT_FEATURE(stack_size) {
    static const CatFeature f = {.id = "stack-size", .health = stack_size_health};
    cat_feature_register(&f);
}
