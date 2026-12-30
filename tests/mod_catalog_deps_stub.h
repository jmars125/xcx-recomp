// For a test that compiles mod_catalog_deps.c without ui_text.c: its other half (the version ranges) and a menu_text
// whose text takes no arguments. tests/mod_catalog_deps_check.c uses the real English texts instead.
#include "../runtime/mod_catalog_version.c"
#include "../runtime/ui_text.h"

const char *menu_text(UiTextId id) { (void)id; return "unmet"; }
