// runtime/battle_actors.c and runtime/target_lines.c on a fake game memory, for tests/target_lines_test.py: the actor
// registry's walk, handles with their serials (on foot and the second block), the leader on foot and in a Skell, which
// arcs each value of the setting gives, fighters that join, fall or change target between two walks, and the arcs'
// shape and motion (runtime/target_arcs.c). No game files.
#include <stdio.h>
#include "../runtime/battle_actors.c"
#include "../runtime/target_lines.c"
#include "../runtime/target_arcs.c"

static int fails, checks;
#define WANT(cond, ...)                                                                                               \
    do {                                                                                                              \
        checks++;                                                                                                     \
        if (!(cond)) fails++, printf("FAIL line %d: ", __LINE__), printf(__VA_ARGS__), puts("");                      \
    } while (0)

// ---- the fake memory: one heap block; the module's few words are answered by address
enum {
    HEAP_SIZE = 0x200000, TABLE = 0x1000, REG = 0x60000, PARTY_OBJ = 0x61000, GROUP0 = 0x62000, NODES = 0x70000,
    ACTORS = 0x100000, BODIES = 0x180000,
};
#define HEAP 0x400000000ull
static uint8_t heap[HEAP_SIZE];
static uint32_t event_state;
static int reads, movie, no_slots;
static uint64_t now = 1000000000ull;
static unsigned version;
static const char *setting = "off";
const char rt_game_name[] = "2.0.0";

static void w64(uint32_t o, uint64_t v) { memcpy(heap + o, &v, 8); }
static void w32(uint32_t o, uint32_t v) { memcpy(heap + o, &v, 4); }

int plat_mem_read(uint64_t a, void *out, size_t n) {
    reads++;
    uint64_t v = 0;
    if (a == MAIN + REGISTRY_GOT) v = HEAP + REG;
    else if (a == MAIN + HANDLES_GOT) v = HEAP + TABLE;
    else if (a == MAIN + PARTY_GOT) v = HEAP + PARTY_OBJ;
    else if (a == MAIN + 0x1fefaf4) v = event_state;
    else {
        if (no_slots && a == HEAP + PARTY_OBJ + 0xc && n > 4) return 0;
        if (a < HEAP || a - HEAP > HEAP_SIZE || n > HEAP_SIZE - (a - HEAP)) return 0;
        memcpy(out, heap + (a - HEAP), n);
        return 1;
    }
    memcpy(out, &v, n);
    return 1;
}
uint64_t plat_now_ns(void) { return now; }
int movie_playing(void) { return movie; }
unsigned cfg_version(void) { return version; }
const char *cfg_value(const char *name) { return !strcmp(name, "XCX_TARGET_LINES") ? setting : ""; }
void rt_log(const char *fmt, ...) { (void)fmt; }

// ---- actors: index i lives at ACTORS + i * 0x400; block: the handle table's second block (bit 31 set)
typedef struct { uint32_t h, at; } Who;
static uint32_t nact, nnode;
static uint32_t entry_of(uint32_t h) {
    return h & 0x80000000u ? TABLE + 0x1a028 + ((h >> 19) & 0xfff) * 0x18 : TABLE + (h >> 19) * 0x18;
}
static Who actor(int group, int block, float x) {
    const uint32_t i = ++nact, serial = 0x100 + i, h = (block ? 0x80000000u : 0) | i << 19 | serial;
    const uint32_t at = ACTORS + i * 0x400, node = NODES + ++nnode * 0x20;
    const uint32_t head = NODES - 0x1000 + (uint32_t)group * 0x20;
    w64(entry_of(h) + 0x10, HEAP + at), w32(entry_of(h) + 0x20, serial);
    const float p[3] = {x, 1, 2};
    memcpy(heap + at + 0x50, p, sizeof p);
    const uint32_t grp = GROUP0 + (uint32_t)group * 0x100;
    if (!*(uint64_t *)(heap + REG + 0x70 + 8 * group)) {
        w64(REG + 0x70 + 8 * (uint32_t)group, HEAP + grp), w32(grp + 0x84, 1u << group), w64(grp + 0x20, HEAP + head);
        w64(head, HEAP + head);   // empty: the sentinel names itself
    }
    uint64_t first;
    memcpy(&first, heap + head, 8);
    w64(node, first), w32(node + 0x10, h), w64(head, HEAP + node);
    return (Who){h, at};
}
// its model part and the two points of its body: the middle, height over the feet, and the top, 4 m over the middle
static void body(Who a, float height) {
    const uint32_t m = BODIES + (a.at - ACTORS);
    float p[3];
    memcpy(p, heap + a.at + 0x50, sizeof p), p[1] += height;
    w64(a.at + 0xa0, HEAP + m), w64(m + 0x1f0, HEAP + m + 0x200), memcpy(heap + m + 0x250, p, sizeof p);
    p[1] += 4, memcpy(heap + m + 0x230, p, sizeof p);
}
static void fights(Who a, int on) { heap[a.at + 0xb6] = on ? 0x20 : 0; }
static void target(Who a, uint32_t h) { w32(a.at + 0x138, h); }
static void drive(Who a, int foot) {
    heap[PARTY_OBJ + 0x16] = (uint8_t)foot, w32(PARTY_OBJ + (foot ? 0xc : 0x10), a.h);
}
static void set(const char *v) { setting = v, version++; }

static RtTargetLine L[64];
// the arcs a frame later, and after the next walk
static int arcs(void) {   // as each frame asks (vk_lines.c)
    now += 16000000;
    return rt_target_lines_live() ? rt_target_lines(rt_target_lines_mode(), L, 64) : 0;
}
static int arcs_walk(void) { return now += 300000000, arcs(); }
static int kinds(int n, int kind) {
    int c = 0;
    for (int i = 0; i < n; i++) c += L[i].kind == kind;
    return c;
}

// ---- the shape (target_arcs.c): a camera at the origin looking down -z, 90 degrees high, over a 1280 x 720 picture
static const float CAM[24] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.5625f, 0, 0, 0, 0, -1, 0, 0, 0, 0, -1, -0.1f};
static TargetArcVertex V[TARGET_ARCS_VERTICES];
static const float *cam = CAM;
static int drawn_at(uint64_t t, const RtTargetLine *l, int n) { return target_arcs(l, n, cam, 1280, 720, t, V); }
static RtTargetLine line_to(int kind, uint32_t from, uint32_t to, float x0, float x1) {
    return (RtTargetLine){{x0, 0, -10}, {x1, 0, -10}, -1.2f, -1.2f, kind, from, to};
}
// the stroke's farthest point to the right, its widest half width and strongest opacity, of the vertices [a, b)
static float far_x(int a, int b) { float x = -1e9f; for (; a < b; a++) if (V[a].x > x) x = V[a].x; return x; }
static float widest(int a, int b) { float w = 0; for (; a < b; a++) if (V[a].half > w) w = V[a].half; return w; }
static uint32_t strongest(int a, int b) { uint32_t o = 0; for (; a < b; a++) if (V[a].rgba >> 24 > o) o = V[a].rgba >> 24; return o; }

static void shape(void) {
    const uint64_t MS = 1000000, t0 = 50000 * MS;
    RtTargetLine a = line_to(RT_TL_PARTY, 1, 2, -5, 5), b = line_to(RT_TL_ENEMY, 2, 1, 5, -5);
    const float right = 640 + 5 * 36;   // 5 m to the right at 10 m away
    WANT(drawn_at(t0 - 100 * MS, &a, 0) == 0 && !target_arcs_fading(t0 - 100 * MS), "no arcs: something to draw");
    // the draw-on: 1.2 s, behind the even pace at first, there at the end
    int n = drawn_at(t0, &a, 1);
    for (int i = 1; i <= 37; i++) n = drawn_at(t0 + (uint64_t)i * 16 * MS, &a, 1);
    const float half_way = far_x(0, n);
    WANT(half_way > 640 - 5 * 36 && half_way < 640, "half the time: the end at %.0f", half_way);
    for (int i = 38; i <= 80; i++) n = drawn_at(t0 + (uint64_t)i * 16 * MS, &a, 1);
    WANT(n == 2 * 2 * TARGET_ARC_POINTS + 2, "one whole arc: %d vertices", n);
    WANT(fabsf(far_x(0, n) - right) < 3, "drawn: the end at %.1f, not %.1f", far_x(0, n), right);
    WANT(V[0].half < 0.51f && V[n - 1].half < 0.51f && V[0].rgba >> 24 == 0 && V[n - 1].rgba >> 24 == 0, "no point at the ends");
    WANT(fabsf(widest(2 * TARGET_ARC_POINTS + 2, n) - 1) < 0.01f, "the core's half width %.2f", widest(2 * TARGET_ARC_POINTS + 2, n));
    WANT(strongest(0, n) == (uint32_t)(235 * 0.85f), "the party's strongest: %u", strongest(0, n));
    WANT((V[n - 60].rgba & 0xffffff) == (106u | 203u << 8 | 251u << 16), "the party's color %06x", V[n - 60].rgba & 0xffffff);
    int bad = 0;
    for (int i = 0; i < n; i++) bad += !isfinite(V[i].x) || !isfinite(V[i].y) || fabsf(V[i].across) < V[i].half;
    WANT(!bad, "%d bad vertices", bad);
    uint64_t t = t0 + 80 * 16 * MS;

    // a pair that attack each other: two arcs, the enemy's after the party's whatever the order they come in
    const RtTargetLine pair[2] = {b, a};
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, pair, 2);
    const int one = 2 * 2 * TARGET_ARC_POINTS + 2;
    WANT(n == 2 * one + 2, "a pair: %d vertices", n);
    WANT((V[10].rgba & 0xff) == 106 && (V[n - 60].rgba & 0xff) == 232, "the enemy's arc is not on top");
    // and they lie apart: the enemy's rises higher, seen from the side; each leans to its own right, seen along it
    const int mid = TARGET_ARC_POINTS - 1;   // a strip's middle point: the first of its two vertices
    const float up = V[mid].y - V[one + 2 + mid].y;
    WANT(up > 8 && up < 20, "the enemy's arc is %.1f px higher", up);
    WANT(V[mid].rgba >> 24 == (uint32_t)(56 * 0.85f), "the party's middle: opacity %u", V[mid].rgba >> 24);
    WANT(V[16].rgba >> 24 < V[mid].rgba >> 24, "the party's arc does not start fainter");
    {
        RtTargetLine in = a, back = b;
        in.from[0] = in.to[0] = back.from[0] = back.to[0] = 0;
        in.from[2] = back.to[2] = -14, in.to[2] = back.from[2] = -6;
        const RtTargetLine along[2] = {in, back};
        for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, along, 2);
        float left = 1e9f, right_x = -1e9f;
        for (int i = 0; i < n; i++) {
            if ((V[i].rgba & 0xff) == 106) left = fminf(left, V[i].x);
            else right_x = fmaxf(right_x, V[i].x);
        }
        const float apart = fabsf(left - 640) + fabsf(right_x - 640);
        WANT(apart > 25, "along the view the pair is %.1f px apart", apart);
        for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, pair, 2);   // back to the side
    }

    // a change of target: the end goes over, half way in the middle of the time, and the arc is not drawn on again
    a = line_to(RT_TL_PARTY, 1, 3, -5, 1);
    n = drawn_at(t += 16 * MS, &a, 1);
    WANT(fabsf(far_x(0, one) - right) < 3, "a new target: the end jumped to %.1f", far_x(0, one));
    for (int i = 0; i < 31; i++) n = drawn_at(t += 16 * MS, &a, 1);   // 0.5 of 1 s
    WANT(n == one && fabsf(far_x(0, n) - (640 + 3 * 36)) < 8, "half way: %d vertices, the end at %.1f", n, far_x(0, n));
    for (int i = 0; i < 35; i++) n = drawn_at(t += 16 * MS, &a, 1);
    WANT(fabsf(far_x(0, n) - (640 + 36)) < 3, "turned: the end at %.1f", far_x(0, n));

    // an attack on the player is thicker, also when it turns into one with the same target (out of a Skell)
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, &b, 1);
    b.kind = RT_TL_ON_YOU;
    for (int i = 0; i < 40; i++) n = drawn_at(t += 16 * MS, &b, 1);
    WANT(n == one && fabsf(widest(2 * TARGET_ARC_POINTS + 2, n) - 1.5f) < 0.01f, "on you: half width %.2f", widest(2 * TARGET_ARC_POINTS + 2, n));

    // a long frame: the arc goes on. A real end: it fades within 150 ms, and a new one draws on again
    n = drawn_at(t += 700 * MS, &b, 1);
    WANT(n == one && V[n - 60].rgba >> 24 == 235, "a long frame drew the arc on again");
    n = drawn_at(t += 75 * MS, &b, 0);
    WANT(n == one && target_arcs_fading(t) && strongest(0, n) > 100 && strongest(0, n) < 130, "fading: %u", strongest(0, n));
    n = drawn_at(t += 100 * MS, &b, 0);
    WANT(n == 0 && !target_arcs_fading(t), "faded: %d vertices", n);
    n = drawn_at(t += 16 * MS, &b, 1);
    WANT(strongest(0, n) == 0, "back after its end: not drawn on again");

    // a giant: the end at its chest over the picture slides down to 22% of the height, and no farther than its knees
    RtTargetLine g = line_to(RT_TL_PARTY, 88, 1, -5, 5);
    g.to[1] = 30, g.to_feet = -8;
    t += 1000 * MS, drawn_at(t, &g, 0), drawn_at(t += 16 * MS, &g, 1);
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, &g, 1);
    WANT(fabsf(V[n - 1].y - 0.22f * 720) < 3, "a giant: the end at %.1f of 720", V[n - 1].y);
    // its feet over the picture's 22% line as well: the end stops 1.2 m over them
    g.from_id = 89, g.to_feet = 8;
    t += 1000 * MS, drawn_at(t, &g, 0), drawn_at(t += 16 * MS, &g, 1);
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, &g, 1);
    WANT(fabsf(V[n - 1].y - (360 - 9.2f * 36)) < 3, "a giant up a hill: the end at %.1f, not 1.2 m over its feet", V[n - 1].y);

    // beside one with the camera looking 45 degrees up: its feet are behind the camera, its chest over the picture
    const float c45 = 0.70710678f;
    const float up45[24] = {1, 0, 0, 0, 0, c45, c45, 0, 0, -c45, c45, 0, 0.5625f, 0, 0, 0, 0, -1, 0, 0, 0, 0, -1, -0.1f};
    g = line_to(RT_TL_PARTY, 90, 1, 0, 0);
    g.from[1] = 3, g.from[2] = -3, g.from_feet = 1.8f, g.to[1] = 9, g.to[2] = -2, g.to_feet = -31.2f;
    cam = up45, t += 1000 * MS, drawn_at(t, &g, 0), drawn_at(t += 16 * MS, &g, 1);
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, &g, 1);
    WANT(n > 4 && fabsf(V[n - 1].y - 0.22f * 720) < 3, "looking up at a giant: %d vertices, the end at %.1f", n, n ? V[n - 1].y : 0);
    cam = CAM;

    // behind the camera, cut by it part way, and every arc at once
    RtTargetLine c = b;
    c.from_id = 77, c.from[2] = 5, c.to[2] = 8;
    t += 1000 * MS, drawn_at(t, &c, 0), drawn_at(t += 16 * MS, &c, 1);
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, &c, 1);
    WANT(n == 0, "behind the camera: %d vertices", n);
    c.to[2] = -8;
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, &c, 1);
    bad = 0;
    for (int i = 0; i < n; i++) bad += !isfinite(V[i].x) || !isfinite(V[i].y) || fabsf(V[i].x) > 4000 || fabsf(V[i].y) > 4000;
    WANT(n > 4 && n < one && !bad, "from behind the camera: %d vertices, %d bad", n, bad);
    static RtTargetLine many[TARGET_ARCS_MAX + 8];
    for (int i = 0; i < TARGET_ARCS_MAX + 8; i++) many[i] = line_to(RT_TL_ENEMY, 100 + (uint32_t)i, 1, -5 + 0.1f * (float)i, 5);
    for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, many, TARGET_ARCS_MAX + 8);
    WANT(n == TARGET_ARCS_MAX * (one + 2) - 2 && n <= TARGET_ARCS_VERTICES, "all arcs: %d of %d", n, TARGET_ARCS_VERTICES);

    // along the view: the arc comes down where it went up, and is round at its top instead of a spike
    for (int lean = 0; lean < 20; lean++) {
        RtTargetLine e = line_to(RT_TL_ON_YOU, 300 + (uint32_t)lean, 1, 0.1f * (float)(lean - 10), 0);
        e.from[2] = -18, e.to[2] = -4;
        t += 1000 * MS, drawn_at(t, &e, 0), drawn_at(t += 16 * MS, &e, 1);
        for (int i = 0; i < 80; i++) n = drawn_at(t += 16 * MS, &e, 1);
        float spike = 0;
        for (int i = 0; i + 1 < n; i += 2) {   // a pair: the stroke's two sides at one point
            const float reach = V[i].half + 1, x = V[i].x - V[i + 1].x, y = V[i].y - V[i + 1].y;
            const int joint = i && V[i].x == V[i - 1].x && V[i].y == V[i - 1].y;   // of two strips: no area
            if (!joint) spike = fmaxf(spike, sqrtf(x * x + y * y) / (2 * reach));
        }
        int close = 0;   // points in nearly the same place are one
        for (int i = 2; i + 3 < n; i += 2) {
            const float x0 = (V[i].x + V[i + 1].x) / 2, y0 = (V[i].y + V[i + 1].y) / 2;
            const float x1 = (V[i + 2].x + V[i + 3].x) / 2, y1 = (V[i + 2].y + V[i + 3].y) / 2, half = V[i].half;
            const float step = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
            const int plain = V[i].across == -V[i + 1].across && V[i + 2].across == -V[i + 3].across;   // no round join
            close += plain && half > 3 && step > 0.01f && step < half * 0.4f;
        }
        WANT(!close, "along the view %d: %d points closer than the stroke allows", lean, close);
        WANT(n > 40 && spike < 1.2f, "along the view %d: %d vertices, %.2f times as wide as the stroke", lean, n, spike);
    }
}

int main(void) {
    shape();
    const Who cross = actor(2, 0, 1), elma = actor(2, 0, 2), skell = actor(4, 1, 3);
    const Who foe = actor(5, 1, 10), foe2 = actor(5, 1, 20), idle = actor(5, 1, 30), prop = actor(7, 0, 40);
    drive(cross, 1);
    target(cross, foe.h), target(elma, foe.h), target(foe, cross.h), target(foe2, elma.h);

    reads = 0;
    WANT(rt_target_lines_mode() == 0 && !rt_target_lines_live() && reads == 0, "off read the game %d times", reads);
    set("all");
    WANT(!rt_target_lines_live() && arcs() == 0, "arcs outside a fight");

    // the player attacks from out of reach: only they fight so far
    fights(cross, 1);
    int n = arcs();
    WANT(n == 1 && L[0].from_id == cross.h && L[0].to_id == foe.h, "the first attack: %d", n);
    target(foe, 0), n = arcs();
    WANT(n == 1, "the first attack on an enemy with no target: %d", n);
    set("enemies");
    WANT(arcs() == 0, "the first attack, only enemies");
    set("all");
    target(cross, foe2.h), n = arcs();
    WANT(n == 1 && L[0].to_id == foe2.h, "the first attack goes to another enemy: %d", n);
    target(cross, elma.h);
    WANT(arcs() == 0, "a target on the player's side");
    target(cross, foe.h), target(foe, cross.h);

    fights(elma, 1), fights(foe, 1), fights(foe2, 1), fights(prop, 1), target(prop, cross.h);
    n = arcs_walk();
    WANT(rt_target_lines_live() && n == 4, "all: %d arcs", n);
    WANT(kinds(n, RT_TL_PARTY) == 2 && kinds(n, RT_TL_ENEMY) == 1 && kinds(n, RT_TL_ON_YOU) == 1, "all: kinds");
    for (int i = 0; i < n; i++)
        if (L[i].kind == RT_TL_ON_YOU)
            WANT(L[i].from[0] == 10 && L[i].to[0] == 1 && L[i].from_id == foe.h && L[i].to_id == cross.h,
                 "on you: ends");
    set("enemies"), n = arcs();
    WANT(n == 2 && !kinds(n, RT_TL_PARTY), "enemies: %d", n);
    set("on_you"), n = arcs();
    WANT(n == 1 && L[0].kind == RT_TL_ON_YOU, "on_you: %d", n);
    set("sometimes");
    WANT(rt_target_lines_mode() == 0, "an unknown word is off");
    set("all");
    WANT(rt_target_lines(3, L, 2) == 2, "max arcs");

    // between two walks: targets, deaths and gone actors are seen at once, a new fighter at the next walk
    arcs_walk();
    target(foe2, cross.h), n = arcs();
    WANT(kinds(n, RT_TL_ON_YOU) == 2, "a target change between walks");
    fights(foe2, 0), n = arcs();
    WANT(n == 3, "a fallen enemy keeps its arc: %d", n);
    fights(foe2, 1);
    WANT(arcs() == 4, "a fighter missed for one frame is back at the next");
    fights(foe2, 0);
    target(idle, cross.h), fights(idle, 1);
    WANT(arcs() == 3 && arcs_walk() == 4, "a new fighter: the next walk");
    w32(entry_of(idle.h) + 0x20, 0x777), n = arcs();   // its table slot went to another actor
    WANT(n == 3, "a stale handle still resolves: %d", n);
    target(elma, foe2.h);
    WANT(arcs() == 2, "a target outside the fight");
    target(elma, elma.h);
    WANT(arcs() == 2, "its own target");
    target(elma, foe.h);
    fights(foe, 0), n = arcs();
    WANT(n == 0 || (n == 1 && L[0].to_id != foe.h), "the player's target fell: %d", n);
    fights(cross, 0), arcs(), fights(cross, 1), n = arcs();
    WANT(n >= 1 && kinds(n, RT_TL_PARTY) >= 1, "the next fight with the same enemy: %d", n);
    // it leaves this fight too, and the player's own ends later: attacked again, it has its arc at once
    fights(elma, 0), fights(foe, 1), arcs_walk(), fights(foe, 0);
    WANT(arcs() == 0 && arcs_walk() == 0, "the target left the fight");
    fights(cross, 0), arcs(), fights(cross, 1), n = arcs();
    WANT(n == 1 && L[0].to_id == foe.h, "the same enemy attacked again: %d", n);
    // it falls while another value of the setting is on
    fights(foe, 1), set("enemies"), arcs_walk(), fights(foe, 0), arcs(), set("all");
    WANT(arcs() == 0, "a target that fell before the change to All");
    fights(elma, 1), fights(foe, 1), arcs_walk();

    // the leader in a Skell: their own actor there, the pilot's on foot out of it
    fights(cross, 0), drive(skell, 0), fights(skell, 1), target(skell, foe.h), target(foe, skell.h);
    n = arcs_walk();
    WANT(rt_target_lines_live() && n == 3 && kinds(n, RT_TL_ON_YOU) == 1, "in a Skell: %d", n);
    for (int i = 0; i < n; i++) {
        // no model part: 5 m up for a Skell, 1.2 m for anyone else
        WANT(L[i].from[1] == (L[i].from_id == skell.h ? 6.0f : 2.2f), "an end without a body point: %g", L[i].from[1]);
        WANT(L[i].to[1] == (L[i].to_id == skell.h ? 6.0f : 2.2f), "an end without a body point: %g", L[i].to[1]);
    }

    // the game leaves the pilot inside fighting, with a target; so it does the Skell they get out of
    fights(cross, 1), target(cross, foe.h), n = arcs_walk();
    WANT(n == 3, "the pilot in the Skell has an arc too: %d", n);
    for (int i = 0; i < n; i++) WANT(L[i].from_id != cross.h, "an arc from the pilot in the Skell");
    target(foe, cross.h), n = arcs();
    WANT(n == 3 && kinds(n, RT_TL_ON_YOU) == 1, "an attack on the pilot in the Skell: %d", n);
    drive(cross, 1), n = arcs();
    WANT(n == 3 && kinds(n, RT_TL_ON_YOU) == 1, "out of the Skell: %d", n);
    for (int i = 0; i < n; i++) WANT(L[i].from_id != skell.h, "an arc from the empty Skell");
    target(foe, skell.h), n = arcs();
    WANT(n == 3 && kinds(n, RT_TL_ON_YOU) == 0, "an attack on the empty Skell is one on you: %d", n);
    w32(PARTY_OBJ + 0xc + 0x14, elma.h), n = arcs();   // another member, without a Skell
    WANT(n == 3, "a member without a Skell: %d", n);
    w32(PARTY_OBJ + 0x10 + 0x14, skell.h), w32(PARTY_OBJ + 0x10, 0), n = arcs();   // and in one
    WANT(n == 3, "another member in a Skell: %d", n);
    for (int i = 0; i < n; i++) WANT(L[i].from_id != elma.h, "an arc from another pilot in a Skell");
    w32(PARTY_OBJ + 0xc + 0x14, 0), w32(PARTY_OBJ + 0x10 + 0x14, 0);
    // aboard a Skell the last walk did not see fighting: the arcs go on in the next frame, not at the next walk
    drive(cross, 1), fights(skell, 0), target(foe, cross.h), n = arcs_walk();
    WANT(n == 3 && kinds(n, RT_TL_ON_YOU) == 1, "before boarding: %d", n);
    drive(skell, 0), fights(skell, 1), n = arcs();
    WANT(n == 3 && kinds(n, RT_TL_ON_YOU) == 1, "the frame after boarding: %d", n);
    int from_skell = 0;
    for (int i = 0; i < n; i++) from_skell += L[i].from_id == skell.h;
    WANT(from_skell == 1, "the frame after boarding: %d arcs from the Skell", from_skell);
    reads = 0, arcs();
    const int refresh = reads;
    reads = 0, arcs_walk();
    WANT(refresh < reads, "the walk runs every frame aboard a Skell: %d reads, %d with a walk", refresh, reads);
    no_slots = 1;   // the party's slots cannot be read: everyone the game says fights has an arc
    BattlePilot none[BATTLE_PARTY];
    WANT(battle_actor_pilots(none) == 0 && arcs_walk() == 4, "without the party's slots");
    no_slots = 0;
    drive(skell, 0), target(foe, skell.h), fights(cross, 0), arcs_walk();

    body(foe, 10), body(skell, 4.5f), n = arcs();
    WANT(n == 3, "arcs with body points: %d", n);
    for (int i = 0; i < n; i++) {
        WANT(L[i].from_id != foe.h || L[i].from[1] == 12, "a big enemy's chest: %g", L[i].from[1]);
        WANT(L[i].to_id != skell.h || L[i].to[1] == 6.5f, "a Skell's chest: %g", L[i].to[1]);
    }
    body(foe, 300), n = arcs();
    WANT(n == 3, "arcs with body points: %d", n);
    for (int i = 0; i < n; i++) WANT(L[i].from_id != foe.h || L[i].from[1] == 2.2f, "a point far from its feet");
    body(foe, 0.0f / 0.0f), n = arcs();
    for (int i = 0; i < n; i++) WANT(L[i].from_id != foe.h || L[i].from[1] == 2.2f, "a point that is no number");

    event_state = 2;
    WANT(arcs() == 0, "a cutscene");
    event_state = 0, movie = 1;
    WANT(arcs() == 0, "a movie");
    movie = 0;
    const float nan3[3] = {0.0f / 0.0f, 0, 0};
    memcpy(heap + elma.at + 0x50, nan3, sizeof nan3);
    WANT(arcs_walk() == 2, "a position that is no number");
    fights(skell, 0);
    WANT(arcs() == 0 && !rt_target_lines_live(), "the fight is over");

    // a list that never comes back to its head ends at the cap
    BattleActor all[16];
    WANT(battle_actors(all, 16, 0) == 4 && battle_actors(all, 3, 0) == 3, "the walk: four readable, then its maximum");
    const uint32_t last = NODES + 0x20;   // the first node made is the last of its ring
    w64(last, HEAP + last);
    reads = 0;
    battle_actors(all, 16, 1);
    WANT(reads < 8 * PER_GROUP, "a looping list: %d reads", reads);

    printf("%s: %d checks, %d failure(s)\n", fails ? "FAILED" : "ok", checks, fails);
    return fails != 0;
}
