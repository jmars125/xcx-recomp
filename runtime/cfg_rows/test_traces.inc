// Test hooks: debug traces (docs/testing.md, "Debug traces"). Any of these keys set turns the test hooks on.
// Rows: runtime/cfg_rows/README.md.
CFG_KEY("NAV_TRACE")           // ui/mods_page.cpp: log the Mods tab's focus around each pad or arrow press
CFG_KEY("ROMFS_TRACE")         // romfs_mods.c: every distinct path the game looks up, to romfs-trace.txt
CFG_KEY("ROMFS_TRACE_STACK")   // with ROMFS_TRACE: the guest call chain for paths containing this text
