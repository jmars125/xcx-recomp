// A mod's settings page, version 1 or 2 (docs/mod-settings.md): one validator for the two places a page comes from,
// a data mod's mod.json ("settings") and a Lua mod's host.settings.register{version=2,...}. Both are read into a small
// document tree first (mod_page_json, or mod_runtime.c's walk of the Lua table), then mod_page_read checks it and
// fills a ModView. Lua's version 1 pages keep their own reader in mod_runtime.c, unchanged.
//
// Plain C, no platform calls: tests/mod_page_test.py builds it alone.
#pragma once
#include "mod_settings.h"
#include <stddef.h>
#include <string.h>

#define MOD_PAGE_DESC 401        // an English description: 400 bytes at most
#define MOD_PAGE_LABEL_TR 193    // a translated label: 192 bytes (Cyrillic and Chinese take 2-3 bytes a character)
#define MOD_PAGE_DESC_TR 801     // a translated description: 800 bytes
#define MOD_PAGE_LANGS 8         // languages a page's "text" map may hold besides English

// ---- the document tree
enum { MOD_NODE_NULL, MOD_NODE_BOOL, MOD_NODE_NUMBER, MOD_NODE_STRING, MOD_NODE_LIST, MOD_NODE_OBJECT,
       MOD_NODE_EMPTY };   // EMPTY: a Lua table without entries, which may stand for an empty list or object
typedef struct ModPageDoc ModPageDoc;
ModPageDoc *mod_page_doc_new(void);
void mod_page_doc_free(ModPageDoc *d);
// Adds a node under parent (-1: the root, which must come first). key/key_len name it in an object parent (NULL in a
// list); s/n is a string's bytes, num a number's value or a bool's 0/1. The node's index, or -1 past the limits (4096
// nodes, 256 KB of text).
int mod_page_doc_add(ModPageDoc *d, int parent, const char *key, size_t key_len, int type, const char *s, size_t n,
                     double num);

// ---- texts beside the page: English descriptions and the "text" map's translations, by language and key
typedef struct ModPageText ModPageText;
// The text for key in lang (NULL: none). Keys: "title", "desc", "<field>", "<field>.desc", "<field>.<option>",
// "<field>.<option>.desc", "<section>", "<section>.desc", and "<field>.aliases", the field's search words with spaces between
// (that option's label when the field has an option "aliases"). English descriptions and search words are under "en".
const char *mod_page_text(const ModPageText *t, const char *lang, const char *key);
void mod_page_text_free(ModPageText *t);

// 1 when field x is an enum with an option of this id.
static inline int mod_field_option(const ModField *x, const char *id) {
    for (int o = 0; o < x->option_count; o++)
        if (!strcmp(x->options[o].id, id)) return 1;
    return 0;
}

// Reads the page at node (an object). lua: it came from Lua (actions allowed; the caller checks their handler).
// On success fills view's page members (page_id, title, fields, buttons, sections, page_version), sets *text (free
// it with mod_page_text_free; may be NULL when the page has no descriptions or translations) and returns 1. On a
// refusal, returns 0 with the reason in err ("fields[2].options[1]: unknown key \"colour\""); view is then unchanged.
int mod_page_read(const ModPageDoc *d, int node, int lua, ModView *view, ModPageText **text, char *err, size_t cap);

// A mod.json's page: 1 read (as mod_page_read), 0 the file has no "settings", -1 refused or not JSON (err says why;
// it starts with MOD_PAGE_REFUSED when the file is good JSON and only its page is refused: no other start would read it).
#define MOD_PAGE_REFUSED "settings: "
int mod_page_from_json(const char *json, size_t n, ModView *view, ModPageText **text, char *err, size_t cap);

// ---- a page's descriptions and translations by mod id, beside the views (runtime/mod_settings.h): set takes text over
// (NULL drops the mod's), mod_ui_text copies one into out (1 found, 0 none). Safe from any thread.
void mod_ui_text_set(const char *mod, ModPageText *text);
int mod_ui_text(const char *mod, const char *lang, const char *key, char *out, size_t cap);

// ---- pages declared in data mods' mod.json, as the Lua runtime sees them: runtime/mod_data_pages.c installs the
// hooks at start (mod_data_pages_install); without them (the Lua runtime's tests) no mod has one.
void mod_page_hooks(int (*declared)(const char *), int (*value)(const char *, const char *, int *, int *, char *, size_t));
int mod_page_declared(const char *mod);   // its mod.json declares a page: Lua's register is refused
int mod_page_value(const char *mod, const char *field, int *type, int *value, char *option, size_t cap);
