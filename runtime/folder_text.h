// The texts a feature of ours shows while you play, from its mod's folder (mods/<id>/text/<lang>.json, docs/mod-folders.md).
// The feature lists the texts it uses once and asks by number:
//
//     #define CHAIN_TEXTS(X) X(T_COUNTER, "counter", "%d") X(T_LEVEL_UP, "level-up", NULL)
//     enum { CHAIN_TEXTS(FOLDER_TEXT_ID) T_COUNT };
//     static const FolderTextUse uses[T_COUNT] = {CHAIN_TEXTS(FOLDER_TEXT_USE)};
//     static FolderTexts texts = {"my-feature", FOLDER_TEXT_MENU, uses, T_COUNT, NULL};
//     snprintf(out, cap, folder_text(&texts, T_COUNTER), n);
//
// tools/check_mod_folders.py reads these lists (this form, or {"counter", "%d"} written out) and holds the folder to them. A
// feature with texts in both the menu's and the game's language has two FolderTexts.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Whose language the texts are in: the menu's (our overlays and F1), the game's (its own screens), or ROWS: texts that stand in
// for rows of the game's own files, where a language without one leaves the game's line. ROWS are asked with folder_text_in.
enum { FOLDER_TEXT_MENU, FOLDER_TEXT_GAME, FOLDER_TEXT_ROWS };

typedef struct {
    const char *name;   // the text's name in text/<lang>.json
    const char *args;   // a printf format: the conversions the code fills in, in order, as "%d %s", "" for none (a percent
                        // sign is "%%"). NULL: not a format, shown as it is (a percent sign is "%")
} FolderTextUse;
#define FOLDER_TEXT_ID(id, name, args) id,
#define FOLDER_TEXT_USE(id, name, args) [id] = {name, args},

typedef struct {
    const char *mod;    // the mod's folder
    int language;       // FOLDER_TEXT_MENU, _GAME or _ROWS
    const FolderTextUse *use;
    int n;
    const char *const *now;   // folder_text.c's: the n texts in the language last loaded; NULL before the first load
} FolderTexts;

// Text i. Never NULL: the player's language, else English, else the name itself (a text that isn't there, or whose
// conversions aren't those of `args`, so a format is always safe to fill in). Any thread, any number of times a frame:
// one atomic load and an index. A pointer it gave stays valid for the run, also after the language changes.
// The game's words are filled in; {BTN_A}, {BTN_Y}, {BTN_PLUS} and {BTN_MINUS} are the bytes \001 to \004, which the drawing
// code turns into the icon. The game's word is used in a text of the game's language, the English of words.json in any other.
const char *folder_text(const FolderTexts *t, int i);

// Text i in exactly this language ("ja"), NULL when the folder has none there: no English, no name. Valid for the run.
// For ROWS, and for a feature that asks for a language of its own. It may read a file the first time: not on a draw path.
const char *folder_text_in(const FolderTexts *t, const char *lang, int i);

// Loads the texts and keeps them current from then on: folder_text.c loads them again itself after a change of the menu's or
// the game's language, and once the game's own words can be read. A feature calls it once, when it first comes on. It reads
// files: not on a draw path. How many texts fell back to their name (each is logged once), n when there is no text/en.json.
int folder_texts_load(FolderTexts *t);

// Once at boot, after the settings are read: keeps the language the game starts in, which its loaded words are in for the run. A
// feature may load its first texts long after that, when the player has picked another language for the next start.
void folder_texts_start(void);

// Each present (boot.c): makes the texts again after a change of language, and once the game's own words can be read. While
// nothing changed it costs two loads and a compare.
void folder_texts_poll(void);
// The words at once, on the game thread when its tables are known to be loaded (tutorials_mod.c).
void folder_texts_words(void);

// Changes whenever texts were loaded again: who builds something from them (a font's character ranges) compares it.
uint32_t folder_texts_version(void);

#ifdef __cplusplus
}
#endif
