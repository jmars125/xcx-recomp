// Test hooks: the game state (runtime/dev_grant.c, runtime/save_meta.c, docs/testing.md): grants through the game's
// own functions, and the game data object read out. Any of these keys set turns the test hooks on.
// Rows: runtime/cfg_rows/README.md.
CFG_KEY("DEV_GRANT")            // a file of grants (a Skell, flight, items, named settings, ride) once the field is up
CFG_KEY("SAVE_META")            // 1: dump the game data object and a JSON of its known fields (world, commit, plan)
CFG_KEY("SAVE_META_BYTES")      // bytes of the object a dump holds (default 720896, the whole object)
CFG_KEY("SAVE_META_DIR")        // the dumps' folder (default <profile>/save-meta)
CFG_KEY("SAVE_META_EVERY")      // S: also a dump every S seconds in the world (0 to 3600, default 0: none)
CFG_KEY("SAVE_META_FIELDS")     // name:offset:type ...: more JSON fields
CFG_KEY("SAVE_META_SETTLE")     // S: the world dump S seconds after the field is up (default 10)
