// Test hooks: simulated online (runtime/online_route.c, runtime/sim_online.c, runtime/sim_roster.c,
// runtime/squad_local.c). Environment only, never xcx.ini; any of these keys set turns the test hooks on.
// Rows: runtime/cfg_rows/README.md.
CFG_KEY("ONLINE_OWNERS")     // option:owner pairs that override the Online mode's routes ("friends:game,create:ext")
CFG_KEY("SIM_JOINED")        // 1: in a squad as soon as the world loads (Online mode Simulated or Hybrid)
CFG_KEY("SIM_LEAVE_AFTER")   // N: leave the squad N seconds after joining (same modes)
CFG_KEY("SIM_SEED")          // the squad pool's seed (hex), in place of the one roster.txt keeps
CFG_KEY("SIM_DAYS")          // N: days added to the pool's age (levels and latecomers)
CFG_KEY("SIM_HOUR")          // 0-23: the local hour the squad's size follows
CFG_KEY("SQUAD_TASK")        // a forced mission row and counts for squad tasks
CFG_KEY("SQUAD_MINUTES")     // a forced squad task time limit
CFG_KEY("SQUAD_FAKE_KILLS")  // the game's own counter called for kills that never happened
CFG_KEY("SIM_RATE")          // N: squad mates work N times faster, for short tests
