// Character creator test and debug keys (runtime/avatar_hair.c, runtime/avatar_beard.c): scripted runs, pictures, traces and
// tuning. Environment only (test_key), never xcx.ini.
CFG_KEY("BEARD_DUMP")              // avatar_beard.c: dump the facial hair components
CFG_KEY("BEARD_FIELDFIT_OFF")       // avatar_beard.c: leave the facial hair fit in the field off (a control for pictures)
CFG_KEY("BEARD_FITTEST")           // avatar_beard.c: test fit values for the facial hair styles
CFG_KEY("BEARD_NOFIX")             // avatar_beard.c: leave the components' visible flags alone
CFG_KEY("BEARD_OWN_NAME")           // avatar_beard.c: the model name taken as the player's (default "myAvatar"), to check that another name is left alone
CFG_KEY("BEARD_PERF")              // avatar_beard.c: log the facial hair code's timings
CFG_KEY("BEARD_SHOT")              // avatar_beard.c: pictures of the facial hair styles
CFG_KEY("BEARD_TRACE")             // avatar_beard.c: trace the facial hair hooks
CFG_KEY("HAIR_TRACE")              // avatar_hair.c: trace the Modify window
