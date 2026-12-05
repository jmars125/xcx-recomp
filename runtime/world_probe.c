// Test hook (test_hooks.h, docs/testing.md): where the camera is and where it looks, where the party leader is, and
// moving the party (a warp to coordinates, the game's own fast travel by jump id, a saved test spot), for tests that
// need a place and a view. Test plan lines drive it; with no test key set none of it runs.
//
// The camera. The scene's draws share one 0x300-byte vertex c3 block (vk_dlss.c "the scene camera block"): rows 0-2 the
// view (3x4, world to view), rows 3-6 an OpenGL projection (row 6 = (0, 0, -1, 0)), rows 7-10 the view-projection.
// vk_exec_draw hands every draw's c3 binding here (world_probe_note_draw, behind TEST_HOOKS_ON()) while the capture is
// on; per frame the perspective block the most draws used is the scene camera (light shadow cameras are perspective
// too, but draw less), and its view gives the camera position (-R^T t) and the way it looks (-row 2: the view looks
// down -Z). Works with or without DLSS, indoors and out. It is the frame as drawn, one game frame behind the game's own
// camera while it moves. The capture is on with XCX_CAM_LOG, XCX_CAM_PROBE, or a plan with a cam, warp, jump, turn,
// spot or spotsave line.
//
//   XCX_CAM_LOG=<presents>   log "cam: n=<present> w=<world s> pos X Y Z look X Y Z yaw Y pitch P fovy F" that often
//                            (1 to 1000000)
//   plan line "cam <label>"  one such line
//
// The party leader and moving the party: runtime/dev_warp.c (XCX DE 2.0.0 only; another build logs that these lines
// need it; not with XCX_DEV_WARP, whose warp after every load would undo them). Its frame hook makes the moves with the
// game's own functions on the game thread. warp, jump and spot first wait (up to 60 s) until the field is ready: the
// world loaded, the leader present for a second and, with the capture on, the camera drawn near them, and a jump
// asked for before has landed. A move asked for during a load is dropped by the game.
//   pos <label>        log the leader's position, zone and facing
//   warp [<zone>:]<x>,<y>,<z> [@<deg>], warp +<dx>,<dy>,<dz> [@<deg>]   move the party there: within 250 units at once,
//                      farther by the game's map jump (fade, load), facing as now or <deg> (0 +z, 90 +x). The line
//                      waits for the arrival (move_wait), up to 60 s, logs "menu: test warp ...: arrived", then lets
//                      the picture settle (0.5 s, 1.5 s after a map jump for its fade-in). A zone is needed only for a
//                      target in zones 6000 and 7000 (dev_warp.c, Requests).
//   jump <id>          the game's own fast travel to skip travel (jump) id <id> (fade, load, the party placed as the
//                      game does it); the line goes on at once. XCX_START_JUMP=<id> does it once, 8 s after the field
//                      is first ready, with no plan: for a person framing a view by hand.
//   spot <name>        warp to a saved test spot, restore its zoom and turn the camera to its yaw and pitch
//   spotsave <name> [note]   save the place and view as it is now (spots.jsonl and a picture, below)
//   turn <deg>|@<yaw> [pitch], turn relearn   turn the camera with the fake pad's right stick
// turn and spot need XCX_FAKE_PAD (the stick they turn the camera with).
#include "cfg.h"
#include "dev_warp.h"
#include "host.h"
#include "input.h"
#include "input_map.h"
#include "platform/platform.h"
#include "test_hooks.h"
#include "vk.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CAM_SIZE 0x300u
#define POS_LIMIT 1e5f     // a position further out than this in any axis is not a place in the game (dev_warp.h)

static float wrap180(float a) { return remainderf(a, 360.0f); }   // any finite angle into [-180, 180]

// ---------------------------------------------------------------- camera
typedef struct { uint64_t addr; unsigned n; float m[24]; } CamCand;   // m: rows 0-5 (view, projection rows 0-2)
enum { CAM_CANDS = 8, CAM_REJECTS = 64 };
static struct {
    int on;                       // -1 not read yet
    unsigned every;
    uint64_t frame;               // the render frame the candidates belong to
    CamCand c[CAM_CANDS];
    int nc;
    uint64_t rej[CAM_REJECTS];    // this frame's 0x300 blocks that are not perspective cameras: not read again
    int nrej;
} CR = {-1, 0, 0, {{0}}, 0, {0}, 0};

static PlatMutex cam_lock = PLAT_MUTEX_INIT;
static struct { int ok; uint64_t frame; float pos[3], look[3], yaw, pitch, fovy; } CAM;

static void cam_init(void) {
    const char *e = test_key("XCX_CAM_LOG");
    char *end = NULL;
    long every = e ? strtol(e, &end, 10) : 0;
    if (e && (end == e || *end || every < 0 || every > 1000000)) {
        rt_log("world probe: XCX_CAM_LOG=%s is not a count of presents (0 to 1000000); ignored", e);
        every = 0;
    }
    CR.every = (unsigned)every;
    CR.on = CR.every > 0 || test_key_set("XCX_CAM_PROBE");
}

static void cam_publish(void) {
    int best = -1;
    for (int i = 0; i < CR.nc; i++) if (best < 0 || CR.c[i].n > CR.c[best].n) best = i;
    CR.nc = 0, CR.nrej = 0;
    if (best < 0) return;
    const float *m = CR.c[best].m;
    // world to view: v = R p + t, rows i = (R_i0, R_i1, R_i2, t_i); the camera is where v = 0
    float pos[3], look[3];
    for (int j = 0; j < 3; j++) pos[j] = -(m[0 + j] * m[3] + m[4 + j] * m[7] + m[8 + j] * m[11]);
    for (int j = 0; j < 3; j++) look[j] = -m[8 + j];
    float l = sqrtf(look[0] * look[0] + look[1] * look[1] + look[2] * look[2]);
    if (!(l > 0.5f && l < 2.0f)) return;   // not a rotation: not a view matrix
    for (int j = 0; j < 3; j++) look[j] /= l;
    // projection row 1 (m[16..19]) holds 1 / tan(fovy / 2) at [1]
    float fy = m[17] != 0 ? 2.0f * atanf(1.0f / fabsf(m[17])) * 57.2957795f : 0;
    plat_mutex_lock(&cam_lock);
    CAM.ok = 1, CAM.frame = CR.frame;
    memcpy(CAM.pos, pos, sizeof pos), memcpy(CAM.look, look, sizeof look);
    CAM.yaw = atan2f(look[0], look[2]) * 57.2957795f;
    CAM.pitch = asinf(look[1] < -1 ? -1 : look[1] > 1 ? 1 : look[1]) * 57.2957795f;
    CAM.fovy = fy;
    plat_mutex_unlock(&cam_lock);
}

// vk_exec_draw, render thread: a draw's vertex c3 binding.
void world_probe_note_draw(uint64_t addr, uint64_t size, uint64_t frame) {
    if (CR.on <= 0) return;   // set once at start-up (test_world_probe_init), before the first draw
    if (frame != CR.frame) cam_publish(), CR.frame = frame;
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
                told = 1, rt_log("world probe: over %d other 0x300 blocks in a frame; the rest are read per draw", CAM_REJECTS);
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
            rt_log("world probe: more than %d perspective camera blocks in a frame; blocks drawn once give way", CAM_CANDS);
        }
        if (!c) return;
    }
    c->addr = addr, c->n = 1;
    memcpy(c->m, f, sizeof c->m);
}

static int cam_read(float pos[3], float look[3], float *yaw, float *pitch, float *fovy) {
    plat_mutex_lock(&cam_lock);
    int ok = CAM.ok;
    if (ok) {
        if (pos) memcpy(pos, CAM.pos, sizeof CAM.pos);
        if (look) memcpy(look, CAM.look, sizeof CAM.look);
        if (yaw) *yaw = CAM.yaw;
        if (pitch) *pitch = CAM.pitch;
        if (fovy) *fovy = CAM.fovy;
    }
    plat_mutex_unlock(&cam_lock);
    return ok;
}

static int cam_on(void) { return CR.on > 0; }

static uint64_t cam_frame(void) {
    plat_mutex_lock(&cam_lock);
    uint64_t f = CAM.ok ? CAM.frame : 0;
    plat_mutex_unlock(&cam_lock);
    return f;
}

// ---------------------------------------------------------------- the party leader (runtime/dev_warp.c)
#define ARRIVE_CAM 60.0f   // the scene camera this close to the leader: their place is drawn (moves, spots)

static float dist3(const float a[3], const float b[3]) {
    return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

static const char *no_leader_why(void) {
    return dev_warp_available() ? " yet" : " (the 2.0.0 game only)";
}

// The camera, in a frame drawn after frame `after`, is within ARRIVE_CAM of p; always 1 with the capture off.
static int cam_near(const float p[3], uint64_t after) {
    float cp[3];
    return !cam_on() || (cam_frame() > after && cam_read(cp, NULL, NULL, NULL, NULL) && dist3(cp, p) < ARRIVE_CAM);
}

// A jump (jump line, XCX_START_JUMP) asked for and not yet seen to land: the leader moved or the zone changed, and the
// camera is drawn near them, for LAND_HOLD_NS in one zone (the load sets the leader's position as it starts; a landing
// near the place left, as at the barracks' origin, would look landed while the load still runs). A jump to where the
// leader already stands moves nothing: after LAND_STAY_NS (a load takes 2-5 s) it counts as landed too. A move asked
// for before then would be dropped by the load.
#define LAND_NS 60000000000ull
#define LAND_HOLD_NS 1000000000ull
#define LAND_STAY_NS 10000000000ull
static struct { int on; uint32_t zone, hold_zone; uint64_t t0, cam_frame, hold; float from[3]; char what[48]; } JP;

static void jump_watch(void) {
    if (!JP.on) return;
    uint64_t dt = plat_now_ns() - JP.t0;
    float p[3];
    uint32_t z = dev_warp_zone();
    int there = !dev_warp_pending() && test_world_loaded() && dev_warp_player_pos(p) &&
                (dist3(p, JP.from) > 0.5f || z != JP.zone || dt >= LAND_STAY_NS) && cam_near(p, JP.cam_frame);
    if (!there || z != JP.hold_zone || !JP.hold) JP.hold = there ? plat_now_ns() : 0, JP.hold_zone = z;
    if (there && plat_now_ns() - JP.hold >= LAND_HOLD_NS) {
        rt_log("world probe: %s landed at %.3f %.3f %.3f zone %u, %.1f s", JP.what, p[0], p[1], p[2], z, dt / 1e9);
        JP.on = 0;
    } else if (dt >= LAND_NS) {
        rt_log("world probe: %s not seen to land after %.0f s; going on", JP.what, dt / 1e9);
        if (dev_warp_cancel()) rt_log("world probe: %s: its request was still waiting, dropped", JP.what);
        JP.on = 0;
    }
}

static int jump_request(uint32_t id, const char *what) {
    float p[3];
    if (!dev_warp_player_pos(p) || !dev_warp_request_skip(id)) return 0;
    snprintf(JP.what, sizeof JP.what, "%s", what);
    memcpy(JP.from, p, sizeof p);
    JP.zone = dev_warp_zone(), JP.t0 = plat_now_ns(), JP.cam_frame = cam_frame(), JP.hold = 0, JP.on = 1;
    return 1;
}

// The field is ready for a move: the world loaded, the leader present for READY_NS, the camera (capture on) drawn near
// them, no move waiting and no jump still landing. Kept per present by probe_frame.
#define READY_NS 1000000000ull
static uint64_t present_since;

static void ready_watch(void) {
    float p[3];
    if (!test_world_loaded() || !dev_warp_player_pos(p)) present_since = 0;
    else if (!present_since) present_since = plat_now_ns();
}

static int field_ready(void) {
    float p[3];
    return present_since && plat_now_ns() - present_since >= READY_NS && !JP.on && !dev_warp_pending() &&
           dev_warp_player_pos(p) && cam_near(p, 0);
}

// For the warp, spot and jump lines: 1 ready, 0 still waiting (the line returns -1), -1 gave up or no game for it
// (logged). One line waits at a time.
#define WAIT_NS 60000000000ull
static int wait_ready(const char *what) {
    static uint64_t t0;
    if (!dev_warp_available()) {
        rt_log("menu: test %s: NOT moved (the 2.0.0 game only)", what);
        return -1;
    }
    jump_watch();   // the plan's line runs before this present's probe_frame
    if (field_ready()) {
        t0 = 0;
        return 1;
    }
    uint64_t now = plat_now_ns();
    if (!t0) t0 = now;
    if (now - t0 < WAIT_NS) return 0;
    t0 = 0;
    rt_log("menu: test %s: NOT moved (the field was not ready after 60 s: %s)", what,
           !test_world_loaded() ? "not in the world"
           : JP.on              ? "a jump still landing"
           : dev_warp_held()    ? "the dev grant still running"
           : dev_warp_pending() ? "a warp still waiting"
           : !present_since     ? "no party leader"
                                : "the camera not near the leader");
    return -1;
}

// ---------------------------------------------------------------- every present (probe_frame)
static void cam_tick(uint64_t present) {
    static double world0;
    double now = plat_now_ns() / 1e9;
    if (!test_world_loaded()) world0 = 0;
    else if (!world0) world0 = now;
    if (!CR.every || present % CR.every) return;
    float p[3], l[3], yaw, pitch, fy, pl[3];
    if (!cam_read(p, l, &yaw, &pitch, &fy)) return;
    char extra[96] = "";
    if (dev_warp_player_pos(pl)) snprintf(extra, sizeof extra, " player %.3f %.3f %.3f", pl[0], pl[1], pl[2]);
    rt_log("cam: n=%llu w=%.2f pos %.3f %.3f %.3f look %.4f %.4f %.4f yaw %.2f pitch %.2f fovy %.1f%s",
           (unsigned long long)present, world0 ? now - world0 : -1.0, p[0], p[1], p[2], l[0], l[1], l[2], yaw, pitch,
           fy, extra);
}

// ---------------------------------------------------------------- test spots
// A test spot is a place and a view someone picked in the game (the plan line "spotsave"), kept so a test can go
// back there without a save snapshot per place: the leader's position and zone, the camera (position, yaw, pitch, field
// of view), the time of day, the map and a note on why the spot is good. One JSON line each in spots.jsonl (the last
// line with a name wins), the picture beside it as <name>.png. The folder: XCX_SPOT_DIR, else <profile>/test-spots.
// The plan line "spot <name>" goes back: a warp to the leader's spot, then the camera turned until yaw and pitch match
// (face_step); a test sets the time itself (XCX_TIME_OF_DAY from the spot's "time").
static void cam_enable(void) {   // start-up only (test_world_probe_init), before the first draw
    if (!CR.on) rt_log("world probe: camera capture on (the plan reads, moves or turns the camera)");
    CR.on = 1;
}

// A spot's name: letters, digits, '-' and '_', up to 48, and not a name Windows keeps for a device (it names the
// picture file). Matched in spots.jsonl without regard to case, as Windows matches file names.
static int spot_name_ok(const char *s) {
    size_t n = 0;
    for (; s[n]; n++)
        if (!((s[n] >= 'a' && s[n] <= 'z') || (s[n] >= 'A' && s[n] <= 'Z') || (s[n] >= '0' && s[n] <= '9') ||
              s[n] == '-' || s[n] == '_'))
            return 0;
    if (!n || n > 48) return 0;
    static const char *const devices[] = {"CON", "PRN", "AUX", "NUL"};
    for (int i = 0; i < 4; i++) if (!strcasecmp(s, devices[i])) return 0;
    if (n == 4 && (!strncasecmp(s, "COM", 3) || !strncasecmp(s, "LPT", 3)) && s[3] >= '0' && s[3] <= '9') return 0;
    return 1;
}

// The spot folder, or NULL (logged) when its path is too long.
static const char *spot_dir(void) {
    static char dir[512];
    const char *e = test_key("XCX_SPOT_DIR");
    int n = e && *e ? snprintf(dir, sizeof dir, "%s", e) : snprintf(dir, sizeof dir, "%s/test-spots", rt_config()->profile);
    if (n < 0 || n >= (int)sizeof dir) {
        rt_log("spot: the spot folder's path is over %d characters (XCX_SPOT_DIR); no spots", (int)sizeof dir - 1);
        return NULL;
    }
    return dir;
}

static void json_str(FILE *f, const char *s) {
    fputc('"', f);
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') fprintf(f, "\\%c", ch);
        else if (ch == '\n') fputs("\\n", f);
        else if (ch == '\r') continue;
        else if (ch == '\t') fputs("\\t", f);
        else if (ch < 0x20) fprintf(f, "\\u%04x", ch);
        else fputc(ch, f);
    }
    fputc('"', f);
}

// The map name the game's state block holds at main+0x1f97d90+0x148 (2.0.0; an internal id such as "ma9990"); ""
// when unreadable.
static void map_name(char *out, size_t n) {
    out[0] = 0;
    const RtLoaded *m = ldr_module(0);
    char s[16];
    if (!dev_warp_available() || !m || !plat_mem_read(m->base + 0x1f97d90 + 0x148, s, sizeof s)) return;
    size_t i = 0;
    for (; i + 1 < n && i < 15 && s[i] > 0x20 && s[i] < 0x7f; i++) out[i] = s[i];
    out[i] = 0;
}

// Saves the spot as it is now (named name, or spot-<date-time> when name is ""); *pic gets the path for its picture,
// which the caller asks boot.c to write this frame (test_hooks_shot). 0: not saved (logged why).
static int spot_save(const char *note, char *name, size_t namen, char *pic, size_t picn) {
    float cp[3], look[3], yaw, pitch, fy, pl[3];
    if (!cam_read(cp, look, &yaw, &pitch, &fy)) {
        rt_log("spot: not saved: no camera yet (try again in a moment)");
        return 0;
    }
    if (!dev_warp_player_pos(pl)) {
        rt_log("spot: not saved: no party leader%s", no_leader_why());
        return 0;
    }
    if (dist3(cp, pl) > ARRIVE_CAM) {   // the camera of another place: a load not drawn yet
        rt_log("spot: not saved: the camera is %.0f m from the leader (the place is not drawn yet)", dist3(cp, pl));
        return 0;
    }
    const char *dir = spot_dir();
    if (!dir) return 0;
    uint32_t zone = dev_warp_zone();
    char map[16];
    map_name(map, sizeof map);
    double h = rt_day_length_hours();
    char when[32];
    struct tm tmv;
    plat_local_time(&tmv);
    strftime(when, sizeof when, "%Y%m%d-%H%M%S", &tmv);
    if (!name[0]) snprintf(name, namen, "spot-%s", when);   // a plan's spotsave names it itself
    plat_file_mkdir_p(dir);
    snprintf(pic, picn, "%s/%s.png", dir, name);
    char path[700];
    snprintf(path, sizeof path, "%s/spots.jsonl", dir);
    FILE *f = fopen(path, "ab");
    if (!f) {
        rt_log("spot: not saved: could not open %s", path);
        return 0;
    }
    fprintf(f, "{\"name\": \"%s\", \"saved\": \"%s\", \"map\": ", name, when);
    json_str(f, map);
    fprintf(f, ", \"zone\": %u, \"player\": [%.3f, %.3f, %.3f], \"camera\": [%.3f, %.3f, %.3f], \"yaw\": %.2f, "
               "\"pitch\": %.2f, \"fovy\": %.1f, \"time\": ",
            zone, pl[0], pl[1], pl[2], cp[0], cp[1], cp[2], yaw, pitch, fy);
    if (h >= 0) {
        int min = (int)(h * 60 + 0.5) % 1440;   // rounded to the minute: 10:59.6 is 11:00
        fprintf(f, "\"%02d:%02d\"", min / 60, min % 60);
    } else fputs("null", f);
    fputs(", \"note\": ", f);
    json_str(f, note ? note : "");
    fprintf(f, ", \"picture\": \"%s.png\"}\n", name);
    int ok = !ferror(f);
    if (fclose(f)) ok = 0;
    if (!ok) {
        rt_log("spot: not saved: could not write %s", path);
        return 0;
    }
    const char *own = test_key("XCX_SPOT_DIR");
    rt_log("spot: saved %s: player %.3f %.3f %.3f, camera %.3f %.3f %.3f yaw %.2f pitch %.2f, map %s, %s%s", name, pl[0],
           pl[1], pl[2], cp[0], cp[1], cp[2], yaw, pitch, map[0] ? map : "?", path,
           own && *own ? "" : " (the profile's own folder: XCX_SPOT_DIR is not set)");
    return 1;
}

typedef struct { float player[3], yaw, pitch, cam_dist; uint32_t zone; } Spot;

// The line's "name" value equals name, ignoring case.
static int spot_line_is(const char *line, const char *name) {
    const char *k = strstr(line, "\"name\": \"");
    size_t n = strlen(name);
    return k && !strncasecmp(k + 9, name, n) && k[9 + n] == '"';
}

// Reads spot <name> from spots.jsonl: the last well-formed line with that name. 1 when found; a line whose numbers are
// out of range (an edited file) is passed over and logged.
static int spot_find(const char *name, Spot *out) {
    const char *dir = spot_dir();
    if (!dir) return 0;
    char path[700];
    snprintf(path, sizeof path, "%s/spots.jsonl", dir);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char line[4096];
    int found = 0;
    while (fgets(line, sizeof line, f)) {
        if (!spot_line_is(line, name)) continue;
        const char *p = strstr(line, "\"player\": [");
        const char *y = strstr(line, "\"yaw\": ");
        const char *q = strstr(line, "\"pitch\": ");
        const char *c = strstr(line, "\"camera\": [");
        const char *z = strstr(line, "\"zone\": ");
        Spot s;
        float cp[3];
        if (!p || !y || !q || sscanf(p + 11, "%f, %f, %f", &s.player[0], &s.player[1], &s.player[2]) != 3) continue;
        s.yaw = strtof(y + 7, NULL), s.pitch = strtof(q + 9, NULL);
        unsigned long zl = z ? strtoul(z + 8, NULL, 10) : 0;   // no zone: not given (dev_warp.c, Requests)
        int ok = isfinite(s.yaw) && isfinite(s.pitch) && fabsf(s.pitch) <= 90 && zl <= 0xFFFF;
        for (int i = 0; i < 3; i++) ok = ok && isfinite(s.player[i]) && fabsf(s.player[i]) <= POS_LIMIT;
        if (!ok) {
            rt_log("spot: a line for %s in %s is out of range (position, yaw, pitch +-90 or zone); passed over", name, path);
            continue;
        }
        s.yaw = wrap180(s.yaw), s.zone = (uint32_t)zl;
        // the saved camera's distance from the leader (its zoom); -1 without a camera
        s.cam_dist = c && sscanf(c + 11, "%f, %f, %f", &cp[0], &cp[1], &cp[2]) == 3 && isfinite(dist3(cp, s.player))
                         ? dist3(cp, s.player)
                         : -1;
        *out = s, found = 1;
    }
    fclose(f);
    return found;
}

// One frame of turning the camera toward yaw/pitch with the fake pad's right stick. Returns 1 when within tol degrees
// (sticks let go), 0 while turning. Far off (over 8 degrees) the stick is held; near the target it pulses (two frames
// pushed, four let go), as small pushes sit inside the game's stick deadzone and a held one overshoots. Which way the
// stick turns each axis is learned from the first 12 frames that axis is pushed in the boot, then kept for every
// later turn (no wrong-way nudge after the first). A direction learned wrong (the game can still be swinging the
// camera behind the leader after a fast travel while the 12 frames run) would park the camera facing the opposite way
// for good (yaw) or pinned at its limit (pitch), so while an axis's stick is held, every 30 frames its error must have
// shrunk; if not, that axis's direction is flipped (in a run of 62 views, 5 ended ~180 degrees off in yaw
// and 3 pinned at pitch +51 while asked for -20 before this check).
typedef struct { int frames; int sign[2], learned[2], pushed[2]; float start[2]; int held[2]; float held_err[2]; } FaceState;
static FaceState FS;
static void face_begin(void) {   // the stick's direction per axis is learned once per boot and kept
    static int first = 1;
    if (first) memset(&FS, 0, sizeof FS), FS.sign[0] = FS.sign[1] = 1, first = 0;
    FS.frames = 0, FS.held[0] = FS.held[1] = 0;
    for (int i = 0; i < 2; i++) if (!FS.learned[i]) FS.pushed[i] = 0;
}
static void face_relearn(void) {   // the camera behaves differently now: learn the stick directions again
    memset(FS.learned, 0, sizeof FS.learned), memset(FS.pushed, 0, sizeof FS.pushed), FS.sign[0] = FS.sign[1] = 1;
}
static int16_t face_axis(int i, float err, float tol, int frame, float full) {
    if (fabsf(err) < tol) return 0;
    if (!FS.learned[i]) {   // learning: push and see whether the error shrinks
        if (!FS.pushed[i]) FS.start[i] = err;
        if (++FS.pushed[i] > 12) {
            if (fabsf(err) > fabsf(FS.start[i]) - 0.5f) FS.sign[i] = -FS.sign[i];   // no closer: the other way (also at a limit)
            FS.learned[i] = 1;
        }
    }
    float mag;
    if (fabsf(err) > 8) mag = full;
    else if (frame % 6 < 2) mag = 0.45f * 32767;   // a pulse: firm enough to leave the deadzone
    else return 0;
    return (int16_t)(FS.sign[i] * (err > 0 ? 1 : -1) * mag);
}
static int face_step(float want_yaw, float want_pitch, float tol, float *ey_out, float *ep_out) {
    float yaw, pitch;
    int16_t ax[4] = {0, 0, 0, 0};
    if (!cam_read(NULL, NULL, &yaw, &pitch, NULL)) { input_fake_pad_set(ax); return 0; }
    float ey = wrap180(want_yaw - yaw), ep = want_pitch - pitch;
    if (ey_out) *ey_out = ey;
    if (ep_out) *ep_out = ep;
    if (fabsf(ey) < tol && fabsf(ep) < tol * 2) { input_fake_pad_set(ax); return 1; }
    int f = FS.frames++;
    const float err[2] = {ey, ep};
    for (int i = 0; i < 2; i++) {
        if (FS.learned[i] && fabsf(err[i]) > 8) {   // this axis's stick is held: it must be getting closer
            if (!FS.held[i]) FS.held_err[i] = fabsf(err[i]);
            if (++FS.held[i] >= 30) {
                if (fabsf(err[i]) > FS.held_err[i] - 1) {
                    FS.sign[i] = -FS.sign[i];
                    rt_log("world probe: turn: %s error %.1f not shrinking over 30 frames (from %.1f): stick direction flipped",
                           i ? "pitch" : "yaw", err[i], FS.held_err[i]);
                }
                FS.held[i] = 0;
            }
        } else FS.held[i] = 0;
    }
    ax[2] = face_axis(0, ey, tol, f, 24000);
    ax[3] = face_axis(1, ep, tol * 2, f, 18000);
    input_fake_pad_set(ax);
    return 0;
}

// ---------------------------------------------------------------- plan lines (test_plan_op; docs/testing.md)
// Each returns 0 to go on, n > 0 to go on n frames later, -1 to run again next frame (a line that takes frames).

static int line_cam(const char *label, uint64_t frame) {
    (void)frame;
    float p[3], l[3], yaw, pitch, fy;
    if (cam_read(p, l, &yaw, &pitch, &fy))
        rt_log("menu: test cam %s: pos %.3f %.3f %.3f look %.4f %.4f %.4f yaw %.2f pitch %.2f fovy %.1f", label, p[0],
               p[1], p[2], l[0], l[1], l[2], yaw, pitch, fy);
    else rt_log("menu: test cam %s: none yet", label);
    return 0;
}

static int line_pos(const char *label, uint64_t frame) {
    (void)frame;
    float p[3];
    float face = 0;
    if (dev_warp_player_pos(p))
        rt_log("menu: test pos %s: leader %.3f %.3f %.3f zone %u facing %.1f", label, p[0], p[1], p[2], dev_warp_zone(),
               dev_warp_player_facing(&face) ? face : 0.0f);
    else rt_log("menu: test pos %s: none (no party leader%s)", label, no_leader_why());
    return 0;
}

// A move (warp and spot): asked for, then waited for. dev_warp makes it at the game's next frame update; it has arrived
// once the leader has left where they stood, stands within ARRIVE_XZ of the target in x and z (y is where the ground or
// the sea puts them), and the scene camera, in a frame drawn after the move, is within ARRIVE_CAM of them. A map jump
// sets the leader's position when its load starts; the camera only follows once the new place is drawn, after the load.
// Not stillness: a test may already be walking the leader. A target the leader already stands on is no move at all
// (a spot run twice), so the facing and the camera stay as they are.
#define ARRIVE_XZ 2.0f
#define ARRIVE_NS 60000000000ull
#define SETTLE_NS 500000000ull       // after a move within the zone
#define SETTLE_JUMP_NS 1500000000ull // after a map jump, which fades in from black after its load
static struct { int on, moved; uint64_t t0, cam_frame; float want[3], from[3]; } MV;

static float xz_off(const float a[3], const float b[3]) {
    return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// Call once wait_ready said ready. 1: asked for (or already there, MV.on stays 0); 0: refused, logged with what.
static int move_start(const char *what, uint32_t zone, const float to[3], float rot) {
    float at[3];
    if (!dev_warp_player_pos(at)) {
        rt_log("menu: test %s: NOT moved (no party leader%s)", what, no_leader_why());
        return 0;
    }
    if (xz_off(at, to) < 1.0f && fabsf(at[1] - to[1]) < 3.0f) {
        rt_log("menu: test %s: the leader is at %.3f %.3f %.3f (arrived, already there)", what, at[0], at[1], at[2]);
        MV.on = 0;
        return 1;
    }
    if (!dev_warp_request(zone, to, rot)) {
        rt_log("menu: test %s: NOT moved (the warp was refused)", what);
        return 0;
    }
    memcpy(MV.want, to, sizeof MV.want), memcpy(MV.from, at, sizeof MV.from);
    MV.on = 1, MV.moved = 0, MV.t0 = plat_now_ns(), MV.cam_frame = cam_frame();
    return 1;
}

// 0 while on the way; 1 once arrived, 2 given up (logged).
static int move_wait(const char *what) {
    if (!MV.on) return 1;
    uint64_t dt = plat_now_ns() - MV.t0;
    float p[3];
    int have = !dev_warp_pending() && test_world_loaded() && dev_warp_player_pos(p);
    if (have && !MV.moved && dist3(p, MV.from) > 0.5f) MV.moved = 1, MV.cam_frame = cam_frame();
    if (have && MV.moved && cam_near(p, MV.cam_frame) && xz_off(p, MV.want) < ARRIVE_XZ) {
        rt_log("menu: test %s: the leader is at %.3f %.3f %.3f (arrived, %.2f m off in x z, %.1f s)", what, p[0], p[1],
               p[2], xz_off(p, MV.want), dt / 1e9);
        MV.on = 0;
        return 1;
    }
    if (dt < ARRIVE_NS) return 0;
    if (dev_warp_cancel()) rt_log("menu: test %s: NOT moved (the warp request was still waiting after %.0f s; dropped)",
                                  what, dt / 1e9);
    else if (have) rt_log("menu: test %s: the leader is at %.3f %.3f %.3f (NOT moved, %.2f m off in x z after %.0f s)",
                          what, p[0], p[1], p[2], xz_off(p, MV.want), dt / 1e9);
    else rt_log("menu: test %s: NOT moved (no party leader after %.0f s)", what, dt / 1e9);
    MV.on = 0;
    return 2;
}

// When the picture has settled after the move just made (dev_warp_last_move says which kind it was).
static uint64_t move_settled_at(void) {
    return plat_now_ns() + (dev_warp_last_move() == DEV_WARP_NEAR ? SETTLE_NS : SETTLE_JUMP_NS);
}

// "[<zone>:]x,y,z" or "+dx,dy,dz": 1 when understood. *rel set for the relative form.
static int parse_target(const char *s, uint32_t *zone, float p[3], int *rel) {
    char *end;
    *zone = 0, *rel = *s == '+';
    if (*rel) s++;
    else if (strchr(s, ':')) {
        unsigned long z = strtoul(s, &end, 10);
        if (end == s || *end != ':' || z > 0xFFFF) return 0;
        *zone = (uint32_t)z, s = end + 1;
    }
    for (int i = 0; i < 3; i++) {
        p[i] = strtof(s, &end);
        if (end == s || !isfinite(p[i]) || fabsf(p[i]) > POS_LIMIT || *end != (i < 2 ? ',' : 0)) return 0;
        s = end + 1;
    }
    return 1;
}

// warp [<zone>:]x,y,z or +dx,dy,dz, [@deg]
static int line_warp(const char *args, uint64_t frame) {
    static char what[96];
    static uint64_t settle;   // nonzero: arrived, waiting for the picture to settle until then
    (void)frame;
    if (settle) {
        if (plat_now_ns() < settle) return -1;
        settle = 0;
        return 0;
    }
    if (MV.on) {
        int r = move_wait(what);
        if (r == 1) settle = move_settled_at();
        return r == 2 ? 0 : -1;
    }
    snprintf(what, sizeof what, "warp %s", args);
    float p[3], at[3], rot = NAN;   // the facing is kept unless the line gives one
    uint32_t zone;
    int rel;
    char tgt[64];
    const char *face = strstr(args, " @");
    size_t tn = face ? (size_t)(face - args) : strlen(args);
    if (face) {
        char *end;
        rot = strtof(face + 2, &end);
        if (end == face + 2 || *end || !isfinite(rot)) tn = sizeof tgt;   // not understood: refused below
    }
    if (tn >= sizeof tgt || (snprintf(tgt, sizeof tgt, "%.*s", (int)tn, args), !parse_target(tgt, &zone, p, &rel))) {
        rt_log("menu: test %s: not [<zone>:]x,y,z or +dx,dy,dz [@deg]", what);
        return 0;
    }
    int ready = wait_ready(what);
    if (ready <= 0) return ready ? 0 : -1;
    if (rel) {
        if (!dev_warp_player_pos(at)) {
            rt_log("menu: test %s: NOT moved (no party leader%s)", what, no_leader_why());
            return 0;
        }
        for (int i = 0; i < 3; i++) p[i] += at[i];
        zone = dev_warp_zone();
        rt_log("menu: test %s: to %.3f,%.3f,%.3f", what, p[0], p[1], p[2]);
    }
    if (!move_start(what, zone, p, rot) || !MV.on) return 0;
    return -1;
}

static int line_jump(const char *args, uint64_t frame) {
    (void)frame;
    char *end;
    unsigned long id = strtoul(args, &end, 10);
    char what[48];
    snprintf(what, sizeof what, "jump %.40s", args);
    if (end == args || *end || !id || id > 0xFFFF) {
        rt_log("menu: test %s: not a jump id (1-65535)", what);
        return 0;
    }
    int ready = wait_ready(what);
    if (ready <= 0) return ready ? 0 : -1;
    if (jump_request((uint32_t)id, what)) rt_log("menu: test %s: asked for", what);
    else rt_log("menu: test %s: NOT asked for (refused)", what);
    return 0;
}

// The camera's zoom (L + right stick: up out, down in) and turn, one frame at a time, for spot and turn.
#define SPOT_STREAM_NS 2500000000ull   // after a spot's move: the world streams in around the leader
static struct {
    int phase;                    // 0 idle, 1 the move, 4 the stream-in until T.until_ns, 2 zoom, 3 face
    uint64_t until, start, moved, until_ns;
    float zoom_want, zoom_last, yaw, pitch;
    char what[64];
} T;

static int turn_frame(uint64_t frame) {
    if (T.phase == 1) {
        int r = move_wait(T.what);
        if (!r) return -1;
        if (r == 2) {   // not there: no point turning the camera
            T.phase = 0;
            return 0;
        }
        T.phase = 4, T.until_ns = plat_now_ns() + SPOT_STREAM_NS;
    }
    if (T.phase == 4) {
        if (plat_now_ns() < T.until_ns) return -1;
        T.phase = T.zoom_want > 0 ? 2 : 3, T.start = 0, T.until = 0;
    }
    if (T.phase == 2) {
        float cp[3], lp[3], d = -1;
        if (!T.start) T.start = T.moved = frame, T.zoom_last = -1;
        if (cam_read(cp, NULL, NULL, NULL, NULL) && dev_warp_player_pos(lp)) d = dist3(cp, lp);
        float err = d - T.zoom_want, tol = 0.4f + 0.04f * T.zoom_want;
        if (d >= 0 && fabsf(d - T.zoom_last) > 0.05f) T.moved = frame;
        T.zoom_last = d;
        // done: close enough, at a zoom limit (no change for 40 frames while pushing), or out of time
        if (!(d < 0 || fabsf(err) <= tol || frame - T.moved > 40 || frame - T.start > 600)) {
            int pulse = fabsf(err) > 3.0f || (frame % 6) < 2;   // near the target: short pushes, so it stops on it
            int16_t ax[4] = {0, 0, 0, (int16_t)(pulse ? (err > 0 ? -30000 : 30000) : 0)};
            input_fake_pad_set(ax);
            input_fake_pad_button(B_L, 1);
            return -1;
        }
        int16_t zero[4] = {0, 0, 0, 0};
        input_fake_pad_set(zero);
        input_fake_pad_button(B_L, 0);
        rt_log("menu: test %s: zoom: camera %.2f m from the leader (want %.2f) after %llu frames%s", T.what, d,
               T.zoom_want, (unsigned long long)(frame - T.start), fabsf(err) <= tol ? "" : " (at a limit or timed out)");
        T.phase = 3, T.start = 0, T.until = frame + 20;
        return -1;
    }
    if (frame < T.until) return -1;
    float ey = 0, ep = 0;
    if (!T.start) T.start = frame, face_begin();
    int there = face_step(T.yaw, T.pitch, 1.0f, &ey, &ep);
    if (!there && frame - T.start < 900) return -1;
    int16_t zero[4] = {0, 0, 0, 0};
    input_fake_pad_set(zero);
    float pl[3] = {0, 0, 0}, yaw = 0, pitch = 0;
    dev_warp_player_pos(pl);
    cam_read(NULL, NULL, &yaw, &pitch, NULL);
    rt_log("menu: test %s: %s: camera yaw %.2f (want %.2f) pitch %.2f (want %.2f) after %llu frames; leader at "
           "%.3f %.3f %.3f", T.what, there ? "facing" : "NOT facing", yaw, T.yaw, pitch, T.pitch,
           (unsigned long long)(frame - T.start), pl[0], pl[1], pl[2]);
    T.phase = 0;
    return 20;   // the camera settles before the next line (a picture)
}

static int need_fake_pad(const char *what) {
    if (input_fake_pad_on()) return 1;
    rt_log("menu: test %s: needs XCX_FAKE_PAD (the camera is turned with its right stick)", what);
    return 0;
}

// turn <degrees>|@<yaw> [pitch]: turn the camera by that much yaw (right +), or to that yaw; pitch kept or set
static int line_turn(const char *args, uint64_t frame) {
    if (T.phase) return turn_frame(frame);
    if (!strcmp(args, "relearn")) {
        face_relearn();
        rt_log("menu: test turn: stick directions relearned");
        return 0;
    }
    snprintf(T.what, sizeof T.what, "turn %.56s", args);
    float yaw = 0, pitch = 0, d = 0, want_pitch = 1000;
    int absolute = args[0] == '@', used = 0;
    int n = sscanf(args + absolute, "%f%n %f%n", &d, &used, &want_pitch, &used);
    if (n < 1 || args[absolute + used] || !isfinite(d) || (n == 2 && !(want_pitch >= -90 && want_pitch <= 90))) {
        rt_log("menu: test %s: not <degrees>|@<yaw> [pitch -90 to 90] or relearn", T.what);
        return 0;
    }
    if (!need_fake_pad(T.what)) return 0;
    if (!cam_read(NULL, NULL, &yaw, &pitch, NULL)) {
        rt_log("menu: test %s: no camera yet", T.what);
        return 0;
    }
    T.phase = 3, T.start = 0, T.until = 0, T.yaw = wrap180(absolute ? d : yaw + d);
    T.pitch = n == 2 ? want_pitch : pitch;
    return -1;
}

// spot <name>: warp to a saved test spot, give the world a moment to stream in, restore the zoom, face its way
static int line_spot(const char *name, uint64_t frame) {
    if (T.phase) return turn_frame(frame);
    snprintf(T.what, sizeof T.what, "spot %.56s", name);
    Spot s;
    if (!spot_name_ok(name)) {
        rt_log("menu: test %s: not a spot name (letters, digits, - and _, up to 48)", T.what);
        return 0;
    }
    if (!need_fake_pad(T.what)) return 0;
    int ready = wait_ready(T.what);
    if (ready <= 0) return ready ? 0 : -1;
    if (!spot_find(name, &s)) {
        rt_log("menu: test %s: not in spots.jsonl (XCX_SPOT_DIR)", T.what);
        return 0;
    }
    s.player[1] += 1.0f;   // a little above the ground: the leader drops onto it
    if (!move_start(T.what, s.zone, s.player, NAN)) return 0;
    T.yaw = s.yaw, T.pitch = s.pitch, T.zoom_want = s.cam_dist;
    T.phase = 1, T.start = 0;
    (void)frame;
    return -1;
}

// spotsave <name> [note]: as it is now, with its picture (written by boot.c this frame)
static int line_spotsave(const char *args, uint64_t frame) {
    (void)frame;
    char pic[700];
    char name[64] = "";
    int nl = (int)strcspn(args, " ");
    if (nl > 48) {
        rt_log("menu: test spotsave %.48s...: NOT saved (a name is letters, digits, - and _, up to 48)", args);
        return 0;
    }
    snprintf(name, sizeof name, "%.*s", nl, args);
    if (name[0] && !spot_name_ok(name)) {
        rt_log("menu: test spotsave %s: NOT saved (a name is letters, digits, - and _, up to 48, not a device name)",
               name);
        return 0;
    }
    if (spot_save(args[nl] ? args + nl + 1 : "", name, sizeof name, pic, sizeof pic)) {
        test_hooks_shot(pic);
        rt_log("menu: test spotsave %s: saved", name);
    } else rt_log("menu: test spotsave %s: NOT saved", name);
    return 2;
}

// XCX_START_JUMP=<id>: one fast travel 8 s after the field is first ready, with no plan running.
static void start_jump_frame(void) {
    static int state;   // 0 waiting for the field, 1 ready since t, 2 done
    static uint64_t t;
    static int id = -1;
    if (state == 2) return;
    if (state == 0) {
        if (id < 0) {
            const char *v = test_key("XCX_START_JUMP");
            if (!v || !*v) { state = 2; return; }
            char *end;
            unsigned long n = strtoul(v, &end, 10);
            if (end == v || *end || !n || n > 0xFFFF) {
                rt_log("world probe: XCX_START_JUMP=%s is not a jump id (1-65535); ignored", v);
                state = 2;
                return;
            }
            id = (int)n;
        }
        if (field_ready()) state = 1, t = plat_now_ns();
        return;
    }
    if (plat_now_ns() - t < 8000000000ull || !field_ready()) return;
    rt_log("world probe: start jump %d (XCX_START_JUMP)%s", id,
           jump_request((uint32_t)id, "start jump") ? "" : ": refused");
    state = 2;
}

static void probe_frame(uint64_t frame) {
    cam_tick(frame);
    ready_watch();
    jump_watch();
    start_jump_frame();
}

// The plan lines; camera: a plan with this line turns the camera capture on from its first frame.
static const struct { const char *name; TestPlanOp run; int camera; } OPS[] = {
    {"cam", line_cam, 1},   {"pos", line_pos, 0},   {"warp", line_warp, 1},         {"jump", line_jump, 1},
    {"turn", line_turn, 1}, {"spot", line_spot, 1}, {"spotsave", line_spotsave, 1},
};

// boot.c, behind TEST_HOOKS_ON(): the plan lines and the per-frame work.
void test_world_probe_init(void) {
    cam_init();
    test_hooks_on_frame(probe_frame);
    for (size_t i = 0; i < sizeof OPS / sizeof OPS[0]; i++) test_plan_op(OPS[i].name, OPS[i].run);
    const char *plan = test_key("XCX_MENU_TEST_CAL");
    FILE *f = plan && *plan ? fopen(plan, "r") : NULL;
    if (!f) return;
    char line[600], op[24];
    for (int ln = 1; fgets(line, sizeof line, f); ln++) {   // a line's first word, as ui/menu.cpp plan_parse reads it
        const char *s = ln == 1 && !memcmp(line, "\xEF\xBB\xBF", 3) ? line + 3 : line;   // UTF-8 BOM
        if (sscanf(s, "%23s", op) != 1) continue;
        for (size_t i = 0; i < sizeof OPS / sizeof OPS[0]; i++)
            if (OPS[i].camera && !strcmp(op, OPS[i].name)) cam_enable();
    }
    fclose(f);
}
