// Target Lines, the mod target-lines: target_lines.c picks the arcs, target_arcs.c shapes them, vk_lines.c draws them
#pragma once
#include <stdint.h>

enum { RT_TL_PARTY, RT_TL_ENEMY, RT_TL_ON_YOU, RT_TL_KINDS };
typedef struct {
    float from[3], to[3];          // world positions: the chests of the fighter and its target (or to_part)
    float from_feet, to_feet;      // the height (y) of their feet
    int kind;                      // RT_TL_*
    uint32_t from_id, to_id;       // the fighter and its target: the same pair keeps them from frame to frame
    int to_part;                   // the body part of the target the arc ends at (the one its fighter goes for), 0 the chest
} RtTargetLine;
int rt_target_lines_available(void);   // this game build has the addresses (the 2.0.0 update)
int rt_target_lines_mode(void);        // 0 off, 1 enemies on you, 2 only enemies, 3 all
int rt_target_lines_live(void);        // on and the player fights
int rt_target_lines(int mode, RtTargetLine *out, int max);   // the arcs to draw now (0 outside fights)
