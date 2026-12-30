// Prints ui_plural_form for a language and the numbers on the command line: "one many" as 0 1.
#include "ui_plural.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    for (int i = 2; i < argc; i++) printf("%d%c", (int)ui_plural_form(argv[1], atoi(argv[i])), i + 1 < argc ? ' ' : '\n');
    printf("%d %d %d\n", ui_plural_id("en", 1, UI_CAT_LIBRARY_GROUP_TAG_ONE, UI_CAT_LIBRARY_GROUP_TAG) == UI_CAT_LIBRARY_GROUP_TAG_ONE,
           ui_plural_id("en", 2, UI_CAT_LIBRARY_GROUP_TAG_ONE, UI_CAT_LIBRARY_GROUP_TAG) == UI_CAT_LIBRARY_GROUP_TAG,
           ui_plural_id("zh-Hans", 1, UI_CAT_LIBRARY_GROUP_TAG_ONE, UI_CAT_LIBRARY_GROUP_TAG) == UI_CAT_LIBRARY_GROUP_TAG);
    return 0;
}
