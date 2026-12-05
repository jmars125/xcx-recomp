// Test hooks: what a draw is (runtime/test_draw.c, runtime/vk_dump.c, docs/testing.md). Any of these keys set turns
// the test hooks on. Rows: runtime/cfg_rows/README.md.
CFG_KEY("DRAW_CALLERS")   // 1|2: the game's draw calls tallied by call site, logged every 5 s (2: every draw)
CFG_KEY("DRAW_HIDE")      // hash,...: draws whose shader or guest code has one of these hashes are skipped
CFG_KEY("DUMP_HOTKEY")    // 1: the frame dump captures on Ctrl+F12 and the plan's framedump line, not at XCX_DUMP
