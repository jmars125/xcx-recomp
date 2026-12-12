// HDR output (vk_hdr.c): on at start (the tonemap shader is swapped as shaders load); the nits apply at once.
// Rows: runtime/cfg_rows/README.md.
CFG_ROW("HDR", "display", "0", "0|1", RESTART)
CFG_CREDIT("HDR", NULL, "jmars125", "TotK Recomp")
CFG_ROW("HDR_PEAK_NITS", "display", "1000", "400..10000", LIVE)
CFG_CREDIT("HDR_PEAK_NITS", NULL, "jmars125", "TotK Recomp")
CFG_ROW("HDR_GAME_NITS", "display", "203", "80..500", LIVE)
CFG_CREDIT("HDR_GAME_NITS", NULL, "jmars125", "TotK Recomp")
CFG_ROW("HDR_UI_NITS", "display", "203", "80..500", LIVE)
CFG_CREDIT("HDR_UI_NITS", NULL, "jmars125", "TotK Recomp")
CFG_ROW("HDR_HUE", "display", "50", "0..100", LIVE)
CFG_CREDIT("HDR_HUE", NULL, "jmars125", "TotK Recomp")
CFG_ROW("HDR_GAMMA", "display", "2.2", "2.2|srgb", LIVE)   // the curve that turns the 8-bit picture into light
CFG_CREDIT("HDR_GAMMA", NULL, "JulienLEUILLIER", NULL)
