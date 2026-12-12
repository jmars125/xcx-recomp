// Game tab, group Online: simulated online (sim_online.c, sim_text.c). Rows: runtime/cfg_rows/README.md.
CFG_ROW("ONLINE_MODE", "game", "off", "off|simulated|coop|hybrid", LIVE)   // sim_online.c: the Online row (sim_online_apply)
CFG_ROW("SIM_ONLINE", NULL, "1", "0|1", RESTART)   // the patch set's key; online_mode decides (online_owners_init)
CFG_ROW("ONLINE_PROMPT", NULL, "1", "0|1", RESTART)   // the load's online prompt's patch set (sim_prompt_answer)
CFG_ROW("COOP_CARD", NULL, "1", "0|1", RESTART)   // the squad screen's first card in Co-op (sim_squad_card)
CFG_ROW("SIM_ACTIVITY", "game", "steady", "quiet|steady|lively", LIVE)   // sim_roster.c: how many squad mates are online
