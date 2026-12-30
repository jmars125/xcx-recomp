// Whether a feature of ours is on, and its choices, now that a mod's folder switches it (docs/mod-folders.md): on while an
// enabled mod names it in "features", the choices from its folder's settings page. A variable of the environment still
// overrides either for one run, for tests; the player's xcx.ini is never read here.
//
// A feature that keeps numbers in the save registers its owner (mod_state_owner) in its boot init, whether it is on or not.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *feature;   // its name in mod.json "features", which is also its mod's id
    const char *env;       // the override, as "XCX_TARGET_LINES"; NULL: none
    const char *on_words;  // the override's values that mean on, as "on" or "on_you|enemies|all"; any other: off
    uint64_t answer;       // mod_switch.c's: the state of the enabled mods the last answer was made from, and the answer
} ModSwitch;

// 1 while the feature is on. Cheap enough for each frame: it asks again only after the enabled mods changed. Any thread.
int mod_switch_on(ModSwitch *s);

// The feature's choice in field: an option's id, "0"/"1" for a switch, a number's digits, copied to out. When the folder or
// the field is missing, or the value isn't one of options ("on_you|enemies|all", NULL: any), def is copied and the answer
// is 0. env as above, taken when it is one of options. It takes a lock and copies: code that asks each frame keeps the
// parsed value and asks again when mod_switch_choices_version changed.
int mod_switch_choice(const ModSwitch *s, const char *field, const char *env, const char *options, const char *def,
                      char *out, size_t cap);
uint32_t mod_switch_choices_version(void);

#ifdef __cplusplus
}
#endif
