// Crash reports for ends the crash handler can't see (boot.c freeze_watch, main.c run_marker_check).
// Rows: runtime/cfg_rows/README.md.
CFG_ROW("FREEZE_REPORT", "diagnostics", "15", "0..120", RESTART)   // seconds without a frame in focus; 0 off
CFG_CREDIT("FREEZE_REPORT", NULL, "TechnoOerba", NULL)
