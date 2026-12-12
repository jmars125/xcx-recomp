// Game tab, group Online: simulated online (sim_online.c, sim_text.c). Rows: runtime/cfg_rows/README.md.
CFG_ROW("ONLINE_MODE", "game", "off", "off|simulated|coop|hybrid", RESTART)   // sim_online.c: the Online row
CFG_ROW("SIM_ONLINE", NULL, "1", "0|1", RESTART)   // the patch set's key; online_mode decides (online_owners_init)
CFG_ROW("SIM_ACTIVITY", "game", "steady", "quiet|steady|lively", LIVE)   // sim_roster.c: how many squad mates are online
CFG_KEY("SQUAD_TASKS_PATCH")   // squad_local.c: the patch set's key, switched at the join and the leave
