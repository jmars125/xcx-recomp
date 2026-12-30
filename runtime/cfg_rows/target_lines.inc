// Target Lines is a mod with a folder now (docs/target-lines.md). This key is only read once, to take an older xcx.ini's choice
// over to the mod (runtime/mod_carry.c); XCX_TARGET_LINES in the environment still overrides the mod, for tests.
// Rows: runtime/cfg_rows/README.md.
CFG_ROW("TARGET_LINES", "game", "off", "off|on_you|enemies|all", LIVE)
CFG_CREDIT("TARGET_LINES", NULL, "TechnoOerba", NULL)
