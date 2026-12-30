// The shape and the motion of the arcs of Target Lines, the mod target-lines: target_lines.c picks the arcs, vk_lines.c draws the
// triangles this file makes of them. Plain arithmetic: no game memory, no Vulkan (tests/target_lines_test.py runs it).
//
// The arc is a curve in the world, rising over the fighters (a quadratic from one fighter to the other through a point
// above the middle, a little higher the farther apart they are), so it does not cover the characters it joins. Colors
// from the game's palette: the party light blue (the HUD's TP blue), enemies red, an enemy attacking you a purer red. A
// soft wide stroke under a 2 px core (at 720 lines; an attack on you: 3 px, so it reads without its color); both ends
// taper to a point, and the party's arcs fade in from the fighter and stay a little see-through, under the enemies'. A
// new arc draws itself from the fighter to the target over 1.2 s, slowly at first; when the fighter turns to another
// target, or the player goes for another body part of the same enemy, the end moves over to it in 0.3 s; an arc that ends
// fades out over 150 ms where it last was (also when a fight ends or a cutscene starts).
#include "target_arcs.h"
#include <math.h>
#include <string.h>

#define CURVE (TARGET_ARC_POINTS - 1)
#define ROUNDS TARGET_ARC_ROUNDS
#define ROUND_STEPS TARGET_ARC_ROUND_STEPS
#define DRAW_NS 1200000000ull
#define TURN_NS 300000000ull
#define OUT_NS 150000000ull

// Each fighter's arc: when it was first seen (the draw-on), when last seen and as drawn then (the fade-out), and its
// last change of target: when, where the end was, how much it looked like an attack on the player and how much it ended at
// a body part (0-1).
static struct {
    uint64_t first, last, turned;
    RtTargetLine l;
    float end[3], end_feet, you, you0, part, part0;
} seen[TARGET_ARCS_MAX];
static uint64_t ran_ns;    // the last call, whether there was an arc or not
static uint64_t last_ns;   // the last call with an arc

int target_arcs_fading(uint64_t now) { return last_ns && now - last_ns <= OUT_NS; }

// ---- the picture
typedef struct {
    const float *m;
    float w, h, ydir;   // ydir: which way the picture's y runs (the projection's row 1; a negative scale: down)
} View;
typedef struct { float x, y; } P2;

static int proj(const View *s, const float p[3], P2 *o) {
    const float *m = s->m;
    float v[3];
    for (int i = 0; i < 3; i++) v[i] = m[4 * i] * p[0] + m[4 * i + 1] * p[1] + m[4 * i + 2] * p[2] + m[4 * i + 3];
    const float w = -v[2];
    if (!(w >= 0.3f)) return 0;   // behind or at the camera
    const float cx = m[12] * v[0] + m[13] * v[1] + m[14] * v[2] + m[15];
    const float cy = m[16] * v[0] + m[17] * v[1] + m[18] * v[2] + m[19];
    o->x = (cx / w * 0.5f + 0.5f) * s->w, o->y = (0.5f + s->ydir * cy / w * 0.5f) * s->h;
    return fabsf(cx / w) < 4 && fabsf(cy / w) < 4;   // far off screen: the curve is cut there
}

#define BEHIND -1e9f
static float at_y(const View *s, const float p[3], float y) {
    const float q[3] = {p[0], y, p[2]};
    P2 o = {0, BEHIND};   // proj leaves it for a point behind the camera
    proj(s, q, &o);
    return o.y;
}

// Lowers a point, no farther than the height low, until it is no higher on the picture than share of its height. With
// the camera looking down, a point high enough is behind it: over the picture too, when low is in front.
static int over(const View *s, const float p[3], float y, float share, int low_behind) {
    const float v = at_y(s, p, y);
    return v == BEHIND ? !low_behind : v < share * s->h;
}
static void in_view(const View *s, float p[3], float low, float share) {
    const int low_behind = at_y(s, p, low) == BEHIND;
    if (p[1] <= low || !over(s, p, p[1], share, low_behind)) return;
    float lo = low, hi = p[1];
    for (int i = 0; i < 12; i++) {   // to a few millimeters
        const float mid = (lo + hi) * 0.5f;
        if (over(s, p, mid, share, low_behind)) hi = mid;
        else lo = mid;
    }
    p[1] = lo;
}

// ---- the strokes
typedef struct { TargetArcVertex *v; int n; } Mesh;

// One visible run of the curve as a strip, joined to the one before by two vertices without area. half: half the width
// at each point; the strip reaches a pixel farther, where the shader's edge fades. An arc seen from one of its ends goes
// up and comes down again in nearly the same place: where it turns back, its outer side goes round the point.
static void vertex(Mesh *o, P2 p, float nx, float ny, float across, float half, uint32_t col) {
    o->v[o->n++] = (TargetArcVertex){p.x + nx * across, p.y + ny * across, across, half, col};
}
static void strip(Mesh *o, const P2 *in, const float *in_half, const uint32_t *in_col, int in_n) {
    P2 p[TARGET_ARC_POINTS], d[TARGET_ARC_POINTS];   // d: each piece's direction
    float half[TARGET_ARC_POINTS];
    uint32_t col[TARGET_ARC_POINTS];
    int n = 0;
    for (int i = 0; i < in_n; i++) {   // points much closer together than the stroke is wide would fold it over itself
        if (n) {
            const float x = in[i].x - p[n - 1].x, y = in[i].y - p[n - 1].y, gap = (in_half[i] + 1.0f) * 0.5f;
            if (x * x + y * y < gap * gap) {
                if (i < in_n - 1 || n == 1) continue;
                n--;   // the last point stays
            }
        }
        p[n] = in[i], half[n] = in_half[i], col[n++] = in_col[i];
    }
    if (n < 2 || o->n + 2 + 2 * n + ROUNDS * (2 * ROUND_STEPS + 4) > TARGET_ARCS_VERTICES) return;
    for (int i = 0; i + 1 < n; i++) {
        const float x = p[i + 1].x - p[i].x, y = p[i + 1].y - p[i].y, len = fmaxf(sqrtf(x * x + y * y), 1e-4f);
        d[i] = (P2){x / len, y / len};
    }
    if (o->n) o->v[o->n] = o->v[o->n - 1], o->n += 2;   // its partner, the new strip's first vertex, is copied below
    const int start = o->n;
    for (int i = 0, rounds = 0; i < n; i++) {
        const P2 a = d[i ? i - 1 : 0], b = d[i < n - 1 ? i : n - 2];
        const float reach = half[i] + 1.0f, dot = a.x * b.x + a.y * b.y, cross = a.x * b.y - a.y * b.x;
        if (dot < 0.5f && rounds < ROUNDS) {   // over 60 degrees
            rounds++;
            vertex(o, p[i], -a.y, a.x, reach, half[i], col[i]), vertex(o, p[i], -a.y, a.x, -reach, half[i], col[i]);
            const float turn = atan2f(cross, dot), out = cross > 0 ? -reach : reach;
            for (int k = 0; k <= ROUND_STEPS; k++) {
                const float t = turn * (float)k / ROUND_STEPS, c = cosf(t), s = sinf(t);
                const float nx = -a.y * c - a.x * s, ny = a.x * c - a.y * s;
                vertex(o, p[i], nx, ny, cross > 0 ? 0 : out, half[i], col[i]);
                vertex(o, p[i], nx, ny, cross > 0 ? out : 0, half[i], col[i]);
            }
            vertex(o, p[i], -b.y, b.x, reach, half[i], col[i]), vertex(o, p[i], -b.y, b.x, -reach, half[i], col[i]);
            continue;
        }
        // the middle of the two directions' normals, longer in a bend so the stroke keeps its width
        float nx = -(a.y + b.y) * 0.5f, ny = (a.x + b.x) * 0.5f;
        const float k = reach / fmaxf(nx * nx + ny * ny, 0.25f);
        nx *= k, ny *= k;
        o->v[o->n++] = (TargetArcVertex){p[i].x + nx, p[i].y + ny, reach, half[i], col[i]};
        o->v[o->n++] = (TargetArcVertex){p[i].x - nx, p[i].y - ny, -reach, half[i], col[i]};
    }
    if (start) o->v[start - 1] = o->v[start];
}

// One arc drawn from its start to g (0-1 of the way), at opacity a; you: 1 an attack on the player, 0 any other; part: 1
// its end is at a body part, 0 at the chest.
static void arc(Mesh *o, const View *s, const RtTargetLine *l, float g, float a, float you, float part) {
    float p0[3] = {l->from[0], l->from[1], l->from[2]}, p2[3] = {l->to[0], l->to[1], l->to[2]};
    // Up close a giant's chest is at the top of the picture or over it: that end slides down its body, as far as 1.2 m
    // over its feet. An end stays under the top 22% of the picture and the curve's top under the top 10%: the arc keeps
    // its shape, and the ends clear the enemy's name and HP bar. At a body part the end stays with the HUD's reticle up to
    // 12%, just under the bar.
    in_view(s, p0, l->from_feet + 1.2f, 0.22f), in_view(s, p2, l->to_feet + 1.2f, 0.22f - 0.1f * part);
    const float dx = p2[0] - p0[0], dz = p2[2] - p0[2], d = sqrtf(dx * dx + dz * dz);
    // The curve's top over the middle of the two ends: clear of heads up close, a low hump far apart (a taller one
    // leaves the screen when the camera is near).
    // Two fighters that target each other have an arc each way between the same two points. So every arc leans to its
    // own right, which parts such a pair, and an enemy's rises higher than the party's, which parts it seen from the
    // side too.
    const float rise = fminf(0.6f + 0.12f * d, 3.5f) * (l->kind == RT_TL_PARTY ? 0.92f : 1.12f);
    const float lean = fminf(0.06f * d, 0.75f), r0 = d > 0.01f ? lean / d : 0.0f;   // at the curve's middle
    float p1[3] = {(p0[0] + p2[0]) * 0.5f, (p0[1] + p2[1]) * 0.5f, (p0[2] + p2[2]) * 0.5f};
    float top[3] = {p1[0] - dz * r0, p1[1] + rise, p1[2] + dx * r0};
    in_view(s, top, p1[1], 0.1f);
    for (int i = 0; i < 3; i++) p1[i] += 2 * (top[i] - p1[i]);   // the control point: twice as far as the middle
    P2 pts[TARGET_ARC_POINTS];
    int ok[TARGET_ARC_POINTS];
    for (int j = 0; j <= CURVE; j++) {
        const float t = g * (float)j / CURVE, a0 = (1 - t) * (1 - t), a1 = 2 * t * (1 - t), a2 = t * t;
        float q[3];
        for (int i = 0; i < 3; i++) q[i] = a0 * p0[i] + a1 * p1[i] + a2 * p2[i];
        ok[j] = proj(s, q, &pts[j]);
    }
    static const float rgb[RT_TL_KINDS][3] = {{106, 203, 251}, {232, 62, 50}, {255, 30, 36}};   // RT_TL_*
    uint32_t color = 0;
    for (int i = 0; i < 3; i++) {
        const float c = l->kind == RT_TL_PARTY ? rgb[RT_TL_PARTY][i]
                                               : rgb[RT_TL_ENEMY][i] * (1 - you) + rgb[RT_TL_ON_YOU][i] * you;
        color |= (uint32_t)c << (8 * i);
    }
    for (int pass = 0; pass < 2; pass++) {   // the soft wide stroke first, the core over it
        const float th = (pass ? 2.0f + you : 7.0f + 2.0f * you) * s->h / 720.0f, opacity = (pass ? 235.0f : 56.0f) * a;
        float half[TARGET_ARC_POINTS];
        uint32_t col[TARGET_ARC_POINTS];
        // Both ends taper to a point over an eighth of the way, and the party's arcs come out of the fighter at half
        // opacity and reach 85% by the middle, so the enemies' stand out among them. Thinner than a pixel a line would
        // break up: from there on it fades instead.
        for (int j = 0; j <= CURVE; j++) {
            const float way = g * (float)j / CURVE, taper = fminf(1.0f, fminf(way, g - way) * 8);
            const float wide = fmaxf(taper, fminf(1.0f, 1.0f / th));
            const float a1 = taper / wide * (l->kind == RT_TL_PARTY ? fminf(0.85f, 0.5f + 0.7f * way) : 1.0f);
            half[j] = th * wide * 0.5f, col[j] = color | (uint32_t)(opacity * a1) << 24;
        }
        for (int j = 0; j <= CURVE;) {   // each visible run of the curve
            while (j <= CURVE && !ok[j]) j++;
            int e = j;
            while (e <= CURVE && ok[e]) e++;
            if (e - j >= 2) strip(o, &pts[j], &half[j], &col[j], e - j);
            j = e;
        }
    }
}

// the draw-on starts slowly and speeds up on its way (from 0.3 to 1.7 times the even pace)
static float drawn(uint64_t first, uint64_t at) {
    const float x = fminf(1.0f, (float)(at - first) / (float)DRAW_NS);
    return 0.3f * x + 0.7f * x * x;
}

// One fighter's arc of this call into its slot: new, going on, or turning to another target.
static void track(const RtTargetLine *in, uint64_t now, uint64_t prev) {
    RtTargetLine l = *in;
    const float on_you = l.kind == RT_TL_ON_YOU, at_part = l.to_part != 0;
    int k = 0;
    while (k < TARGET_ARCS_MAX && (!seen[k].last || seen[k].l.from_id != l.from_id)) k++;
    // New, or back after it faded out: draw it on again. An arc the call before drew goes on after a hitch longer than
    // the fade (a loading stutter), as no frame was drawn meanwhile.
    if (k == TARGET_ARCS_MAX ||
        (now - seen[k].last > OUT_NS && (seen[k].last != prev || now - prev > 2000000000ull))) {
        if (k == TARGET_ARCS_MAX) {   // the slot used longest ago
            k = 0;
            for (int j = 1; j < TARGET_ARCS_MAX; j++) if (seen[j].last < seen[k].last) k = j;
        }
        seen[k].first = now, seen[k].turned = 0, seen[k].you = on_you, seen[k].part = at_part;
    } else if (seen[k].l.to_id != l.to_id || seen[k].l.kind != l.kind || seen[k].l.to_part != l.to_part) {
        // Another target: the end goes over to it from where it is. Or the player got into or out of the Skell it is
        // after: only the look changes. Or the player goes for another body part of the same enemy.
        seen[k].turned = now, seen[k].you0 = seen[k].you, seen[k].part0 = seen[k].part;
        memcpy(seen[k].end, seen[k].l.to, sizeof seen[k].end), seen[k].end_feet = seen[k].l.to_feet;
    }
    if (seen[k].turned) {
        const float x = fminf(1.0f, (float)(now - seen[k].turned) / (float)TURN_NS), e = x * x * (3 - 2 * x);
        for (int j = 0; j < 3; j++) l.to[j] = seen[k].end[j] + e * (l.to[j] - seen[k].end[j]);
        l.to_feet = seen[k].end_feet + e * (l.to_feet - seen[k].end_feet);
        seen[k].you = seen[k].you0 + e * (on_you - seen[k].you0);
        seen[k].part = seen[k].part0 + e * (at_part - seen[k].part0);
        if (x >= 1) seen[k].turned = 0;
    }
    seen[k].last = now, seen[k].l = l;
    last_ns = now;
}

int target_arcs(const RtTargetLine *L, int n, const float m[24], float w, float h, uint64_t now,
                TargetArcVertex out[TARGET_ARCS_VERTICES]) {
    const uint64_t prev = ran_ns;
    ran_ns = now;
    for (int i = 0; i < n && i < TARGET_ARCS_MAX; i++) track(&L[i], now, prev);
    const View s = {m, w, h, m[17] < 0 ? 1.0f : -1.0f};
    Mesh o = {out, 0};
    for (int red = 0; red < 2; red++)   // the enemies' arcs over the party's
        for (int k = 0; k < TARGET_ARCS_MAX; k++) {
            if (!seen[k].last || now - seen[k].last > OUT_NS || (seen[k].l.kind != RT_TL_PARTY) != red) continue;
            // an arc that ended this moment fades out where it last was
            arc(&o, &s, &seen[k].l, drawn(seen[k].first, seen[k].last),
                1.0f - (float)(now - seen[k].last) / (float)OUT_NS, seen[k].you, seen[k].part);
        }
    return o.n;
}
