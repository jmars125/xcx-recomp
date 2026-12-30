// xcx.exe --check-mod <folder>: the notes for a mod's author (mod_catalog_notes.h) outside the game, for a mod's folder anywhere on
// the disk. Needs no game files, settings, profile or window, and writes nothing but its lines on stdout:
//   my-mod/mod.json:12:9: error: logic.rules[0].do[0]: The rules have a mistake: ... [rules-refused]
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

#define MOD_CHECK_ARG "--check-mod"

// main.c, before anything there is set up: the whole run. The exit code: 0 no error (warnings too), 1 an error, 2 no mod's folder.
int mod_check_run(const char *folder);

#ifdef __cplusplus
}
#endif
