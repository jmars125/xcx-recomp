// Test hooks: the perf log and the perf stepper (runtime/perf_step.c, ui/menu.cpp perf_log_tick, docs/testing.md).
// Any of these keys set turns the test hooks on. Rows: runtime/cfg_rows/README.md.
CFG_KEY("PERF_LOG")              // 1: one line a second, the full overlay's numbers
CFG_KEY("PERF_STEP_AUTOSTART")   // seconds in the world before the run starts by itself
CFG_KEY("PERF_STEP_DIR")         // where reports go (default perf-runs in the log folder)
CFG_KEY("PERF_STEP_QUIT")        // 1: the game quits when a run ends
CFG_KEY("PERF_STEP_SECS")        // seconds per value (default 60)
CFG_KEY("PERF_STEP_SETTING")     // the live setting stepped
CFG_KEY("PERF_STEP_SETTLE")      // seconds after each step the report leaves out (default 5)
CFG_KEY("PERF_STEP_SHOTS")       // 1: a picture of the last frame of each value
CFG_KEY("PERF_STEP_VALUES")      // its values, in order
