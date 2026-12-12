// The scene camera: the view and projection the game drew the last frame with (scene_camera_now: the frame being
// drawn). The scene's draws share one 0x300-byte vertex c3 block (vk_upscale.c "the scene camera block"): rows 0-2 the
// view (3x4, world to view), rows 3-6 an OpenGL projection (row 6 = (0, 0, -1, 0)), rows 7-10 the view-projection.
// While something wants it (scene_camera_want: the world probe's test lines; scene_camera_want_now: Target lines),
// vk_exec_draw hands every draw's c3 binding here; per frame the perspective block the most draws used is the scene
// camera (light shadow cameras are perspective too, but draw less). Works with or without DLSS, indoors and out. It is
// the frame as drawn, which can be behind the game's own camera while it moves. Until something asks, vk_exec_draw does
// not call in: nothing is captured. Target lines ask frame by frame (scene_camera_want_now), and the capture stops a
// second after it last asked.
#include "scene_camera.h"
#include "host.h"
#include "platform/platform.h"
#include "vk.h"
#include <math.h>
#include <string.h>

#define CAM_SIZE 0x300u

int scene_camera_on;
static int want_always;          // scene_camera_want: the world probe's test lines
static uint64_t want_until_ns;   // scene_camera_want_now: the capture runs until then
#define WANT_NOW_NS 1000000000ull

typedef struct { uint64_t addr; unsigned n; float m[24]; } CamCand;   // m: rows 0-5 (view, projection rows 0-2)
enum { CAM_CANDS = 8, CAM_REJECTS = 64 };
static struct {                   // render thread only
    uint64_t frame;               // the render frame the candidates belong to
    CamCand c[CAM_CANDS];
    int nc;
    uint64_t rej[CAM_REJECTS];    // this frame's 0x300 blocks that are not perspective cameras: not read again
    int nrej;
} CR;

static PlatMutex cam_lock = PLAT_MUTEX_INIT;
static struct { int ok; uint64_t frame; float m[24]; } CAM;

void scene_camera_want(void) {
    __atomic_store_n(&want_always, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&scene_camera_on, 1, __ATOMIC_RELEASE);
}

// A want_now that lands while publish() is stopping the capture can see the flag still set and leave it; publish() then
// clears it. Harmless: the next frame's want_now sets it again, so the capture misses a frame or two at most.
void scene_camera_want_now(void) {
    __atomic_store_n(&want_until_ns, plat_now_ns() + WANT_NOW_NS, __ATOMIC_RELAXED);
    if (!__atomic_load_n(&scene_camera_on, __ATOMIC_RELAXED)) __atomic_store_n(&scene_camera_on, 1, __ATOMIC_RELEASE);
}

static int is_view(const float m[24]) {   // the view's row 2 is a unit vector in a rotation; else not a view matrix
    const float l = sqrtf(m[8] * m[8] + m[9] * m[9] + m[10] * m[10]);
    return l > 0.5f && l < 2.0f;
}

static int most_used(void) {   // of the frame's candidates so far; -1 none
    int best = -1;
    for (int i = 0; i < CR.nc; i++) if (best < 0 || CR.c[i].n > CR.c[best].n) best = i;
    return best;
}

static int publish(void) {   // once a frame, render thread; 0: the capture stopped
    if (!__atomic_load_n(&want_always, __ATOMIC_RELAXED) &&
        plat_now_ns() > __atomic_load_n(&want_until_ns, __ATOMIC_RELAXED)) {   // nobody asked for a second: stop
        __atomic_store_n(&scene_camera_on, 0, __ATOMIC_RELAXED);
        plat_mutex_lock(&cam_lock);
        CAM.ok = 0;
        plat_mutex_unlock(&cam_lock);
        CR.nc = 0, CR.nrej = 0;
        return 0;
    }
    const int best = most_used();
    CR.nc = 0, CR.nrej = 0;
    if (best < 0) return 1;
    const float *m = CR.c[best].m;
    if (!is_view(m)) return 1;
    plat_mutex_lock(&cam_lock);
    CAM.ok = 1, CAM.frame = CR.frame;
    memcpy(CAM.m, m, sizeof CAM.m);
    plat_mutex_unlock(&cam_lock);
    return 1;
}

void scene_camera_note_draw(uint64_t addr, uint64_t size, uint64_t frame) {
    if (frame != CR.frame) {
        CR.frame = frame;
        if (!publish()) return;   // stopped: this draw starts no candidate a later restart would take as current
    }
    if (size != CAM_SIZE || !addr) return;
    for (int i = 0; i < CR.nc; i++) if (CR.c[i].addr == addr) { CR.c[i].n++; return; }
    for (int i = 0; i < CR.nrej; i++) if (CR.rej[i] == addr) return;
    // the block from the submit's snapshot, else from guest memory once vk_mem_resolve says all of it is backed (as
    // vk_bokeh.c vk_bokeh_draw reads the same block); neither: not a candidate this time, the next draw tries again
    const float *f = (const float *)vk_usnap_bytes(addr, CAM_SIZE);
    VkMemSpan ms;
    if (!f && vk_mem_resolve(addr, CAM_SIZE, &ms)) f = (const float *)(uintptr_t)addr;
    if (!f) return;
    const float *w = f + 6 * 4;
    if (!(w[0] == 0 && w[1] == 0 && w[2] == -1.0f && w[3] == 0)) {   // perspective camera blocks only
        if (CR.nrej < CAM_REJECTS) CR.rej[CR.nrej++] = addr;
        else {
            static int told;
            if (!told)
                told = 1,
                rt_log("scene camera: over %d other 0x300 blocks in a frame; the rest are read per draw", CAM_REJECTS);
        }
        return;
    }
    CamCand *c = NULL;
    if (CR.nc < CAM_CANDS) c = &CR.c[CR.nc++];
    else {   // full: a block seen once so far gives way (the scene camera is drawn with many times a frame)
        for (int i = 0; i < CR.nc; i++) if (CR.c[i].n == 1) { c = &CR.c[i]; break; }
        static int told;
        if (!told) {
            told = 1;
            rt_log("scene camera: more than %d perspective camera blocks in a frame; blocks drawn once give way",
                   CAM_CANDS);
        }
        if (!c) return;
    }
    c->addr = addr, c->n = 1;
    memcpy(c->m, f, sizeof c->m);
}

int scene_camera_get(float m[24], uint64_t *frame) {
    plat_mutex_lock(&cam_lock);
    int ok = CAM.ok;
    if (ok) {
        if (m) memcpy(m, CAM.m, sizeof CAM.m);
        if (frame) *frame = CAM.frame;
    }
    plat_mutex_unlock(&cam_lock);
    return ok;
}

// Render thread, once the scene is drawn: this frame's camera. A frame that has shown no candidate gives the last one
// published, an earlier frame's.
int scene_camera_now(float m[24]) {
    const int best = most_used();
    if (best < 0) return scene_camera_get(m, NULL);
    memcpy(m, CR.c[best].m, sizeof CR.c[best].m);
    return is_view(m);
}
