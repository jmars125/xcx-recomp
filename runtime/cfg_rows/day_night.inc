// Game tab: day length, dawn and dusk, night darkness (day_length.c, dawn_dusk.c).
// Rows: runtime/cfg_rows/README.md.
CFG_ROW("DAY_LENGTH", "game", "24", "0..1440", LIVE)   // real minutes a game day lasts (day_length.c)
CFG_CREDIT("DAY_LENGTH", NULL, "TechnoOerba", NULL)
CFG_ROW("DAWN_DUSK", "game", "original", "original|smoothed|extended", LIVE)   // dawn_dusk.c
CFG_CREDIT("DAWN_DUSK", NULL, "TechnoOerba", NULL)
CFG_ROW("DARK_NIGHTS", "game", "original", "original|darker|darkest", LIVE)   // dawn_dusk.c: Night darkness
CFG_CREDIT("DARK_NIGHTS", NULL, "TechnoOerba", NULL)
