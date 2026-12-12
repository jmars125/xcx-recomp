// The shape of the Target lines (target_arcs.c): from the arcs target_lines.c picked to the triangles vk_lines.c draws.
#pragma once
#include <stdint.h>
#include "target_lines.h"

// A vertex of a stroke: where it is in pixels of the picture, how far across the stroke (pixels from its middle line),
// half the stroke's width there, and the color (R, G, B, A from the low byte up, not premultiplied).
typedef struct {
    float x, y, across, half;
    uint32_t rgba;
} TargetArcVertex;
enum { TARGET_ARCS_MAX = 64, TARGET_ARC_POINTS = 41 };
// where a curve turns back on itself: at most so many round joins a strip, of so many steps
enum { TARGET_ARC_ROUNDS = 3, TARGET_ARC_ROUND_STEPS = 8 };
// every arc whole, both strokes: two vertices a point, two to join a strip to the next, and the round joins; a strip that
// would not fit any more is left out
enum {
    TARGET_ARCS_VERTICES = TARGET_ARCS_MAX * 2 * (TARGET_ARC_POINTS * 2 + 2 + TARGET_ARC_ROUNDS * (TARGET_ARC_ROUND_STEPS * 2 + 4))
};

// The frame's arcs L[0..n) over a picture w x h pixels big, seen through the scene camera m (scene_camera.h), at time
// now: they draw on, turn to a new target and fade out from one call to the next. Writes one triangle strip and returns
// its vertices (0: nothing to draw). One thread only (the arcs are kept).
int target_arcs(const RtTargetLine *L, int n, const float m[24], float w, float h, uint64_t now,
                TargetArcVertex out[TARGET_ARCS_VERTICES]);
int target_arcs_fading(uint64_t now);   // an arc of an earlier call still has to fade out
