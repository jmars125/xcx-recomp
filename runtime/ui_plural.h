// Which form of a counted text to show. A menu text that counts ("%d mods") has one text per form, in separate ids:
// the "many" text is the plain id, "one" is an id of its own. Header only, so a test runs it without the menu.
#pragma once
#include "ui_text.h"

#include <string.h>

typedef enum { UI_PLURAL_ONE = 0, UI_PLURAL_MANY = 1 } UiPlural;

// The form for n in a catalog language code: English and the languages like it have one and many; Chinese,
// Japanese and Korean have a single form.
static inline UiPlural ui_plural_form(const char *lang, int n) {
    if (n < 0) n = -n;
    if (!strncmp(lang, "zh", 2) || !strcmp(lang, "ja") || !strcmp(lang, "ko")) return UI_PLURAL_MANY;
    return n == 1 ? UI_PLURAL_ONE : UI_PLURAL_MANY;
}

// The text id to use for n: one where the language has that form, else many.
// Use: menu_text(ui_plural_id(menu_lang(), n, UI_X_ONE, UI_X)).
static inline UiTextId ui_plural_id(const char *lang, int n, UiTextId one, UiTextId many) {
    return ui_plural_form(lang, n) == UI_PLURAL_ONE ? one : many;
}
