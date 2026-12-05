// Test hooks that find out what a draw is (test_hooks.h, docs/testing.md), with the frame dump (vk_dump.c) that lists
// a frame's draws:
//
//   XCX_DRAW_HIDE=<hash>[,<hash>...]   draws whose vertex or fragment shader has one of these hashes are skipped, to see
//                                      in a picture what a draw of the dump is. A hash is the dump's SPIR-V hash of a
//                                      shader ("vs <hash> fs <hash>" in passes.txt; it changes when our translation
//                                      does) or the FNV-1a hash of a program's guest code ("guest vs <hash>/<length>
//                                      fs ...": the same in every build). Up to 64 hashes, hex, 0x optional.
//   XCX_DRAW_CALLERS=1|2               the game's draw calls tallied by call site: the return address and two more
//                                      frames up the frame-pointer chain, with the vertex or index count. 1: draws of
//                                      more than one instance; 2: every direct draw, and indirect draws. Every 5 s the
//                                      table goes to the log ("draw callers: ...") and starts over. nvn_api_cmd.c
//                                      draw_caller walks the guest stack, with the cached page check its interface
//                                      walk uses.
//   plan line "framedump"              a frame dump capture now, as Ctrl+F12 (needs XCX_DUMP_HOTKEY=1, vk_dump.c)
//
// Both keys are read once at start-up (test_draw_init, behind TEST_HOOKS_ON()), which also allocates their tables, so
// a run without them carries none. Their sites: vk_exec_draw.c prepare_draw (per replayed draw) and nvn_api_cmd.c's
// draw calls (per recorded draw), each one TEST_HOOKS_ON() test first, then the key's own flag.
#include "gfx.h"
#include "host.h"
#include "nvn_obj.h"
#include "platform/platform.h"
#include "test_hooks.h"
#include "vk_exec.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int g_test_draw_hide, g_test_draw_callers;

// ---- XCX_DRAW_HIDE
enum { HIDE_MAX = 64, MEMO_BITS = 12, HIDE_LOG_MAX = 64 };
static uint64_t hide[HIDE_MAX];
static int nhide, nlogged;
// What each shader (by pointer: the shader cache keeps its entries for the run) and each program (by serial: new at
// every nvnProgramSetShaders, never reused) was found to be, so a hash is computed once each. Direct-mapped, like
// vk_exec_draw.c's stagem: a collision only hashes again. Used by the thread that prepares the draws, as stagem is.
typedef struct { uint64_t key; uint8_t kind, hidden; } Memo;   // kind 1 shader, 2 program; 0 empty
static Memo *memo;

static int wanted(uint64_t h) {
    for (int i = 0; i < nhide; i++)
        if (hide[i] == h) return 1;
    return 0;
}

// "hiding the draws of ..." once per shader or program found (again after its memo entry was reused), at most
// HIDE_LOG_MAX lines.
static void hide_log(const char *what) {
    if (nlogged > HIDE_LOG_MAX) return;
    if (nlogged++ == HIDE_LOG_MAX) rt_log("draw hide: more draws hidden; not logged");
    else rt_log("draw hide: hiding the draws of %s", what);
}

static int memo_hidden(uint64_t key, uint8_t kind, const GfxShader *s, const prog_t *p) {
    Memo *m = key ? &memo[(key ^ kind) * 0x9E3779B97F4A7C15ull >> (64 - MEMO_BITS)] : NULL;
    if (m && m->key == key && m->kind == kind) return m->hidden;
    int hid = 0;
    char what[96];
    if (kind == 1) {
        uint64_t h = vk_dump_spirv_hash(s);
        if ((hid = wanted(h))) snprintf(what, sizeof what, "shader %016llx", (unsigned long long)h);
    } else {
        for (int st = 0; st < 2 && !hid; st++) {   // the vertex and fragment code
            uint64_t h;
            uint32_t len;
            if (vk_exec_guest_hash(p, st, &h, &len) && (hid = wanted(h)))
                snprintf(what, sizeof what, "program %llu (guest %s %016llx/%u)", (unsigned long long)key,
                         st ? "fs" : "vs", (unsigned long long)h, len);
        }
    }
    if (!m) return hid;   // a program without a serial: hashed at each of its draws, not logged
    if (hid) hide_log(what);
    *m = (Memo){key, kind, (uint8_t)hid};
    return hid;
}

int test_draw_hidden(const GfxShader *vs, const GfxShader *fs, const void *program) {
    const prog_t *prog = program;
    return (vs && memo_hidden((uintptr_t)vs, 1, vs, NULL)) || (fs && memo_hidden((uintptr_t)fs, 1, fs, NULL)) ||
           (prog && memo_hidden(prog->serial, 2, NULL, prog));
}

static void hide_init(void) {
    if (!test_key_set("XCX_DRAW_HIDE")) return;   // unset, empty or "0": off, as every test key
    const char *e = test_key("XCX_DRAW_HIDE");
    for (const char *q = e; *q;) {
        while (*q == ',' || *q == ' ' || *q == '\t') q++;
        if (!*q) break;
        const char *x = q + (q[0] == '0' && (q[1] == 'x' || q[1] == 'X') ? 2 : 0);
        size_t digits = strspn(x, "0123456789abcdefABCDEF");
        const char *end = x + digits;
        if (*end == '/') end += 1 + strspn(end + 1, "0123456789");   // a guest hash as the dump prints it: /length
        if (!digits || digits > 16 || (*end && *end != ',' && *end != ' ' && *end != '\t')) {
            rt_log("draw hide: XCX_DRAW_HIDE: \"%.40s\" is not a hex hash; the rest of the list is ignored", q);
            break;
        }
        if (nhide == HIDE_MAX) {
            rt_log("draw hide: XCX_DRAW_HIDE: more than %d hashes; the rest are ignored", HIDE_MAX);
            break;
        }
        hide[nhide++] = strtoull(x, NULL, 16);
        q = end;
    }
    if (!nhide) return;
    if (!(memo = calloc((size_t)1 << MEMO_BITS, sizeof *memo))) rt_fatal("draw hide: out of memory");
    rt_log("draw hide: %d hash(es) from XCX_DRAW_HIDE", nhide);
    g_test_draw_hide = 1;
}

// ---- XCX_DRAW_CALLERS
enum { DC_BITS = 11, DC_CAP = 1 << DC_BITS };   // open addressing; a full table drops new sites (counted, logged)
static const uint64_t DC_EVERY_NS = 5000000000ull;
typedef struct { uint64_t lr[3]; int32_t count; uint64_t calls, inst; int32_t imin, imax; } DcEnt;
static DcEnt *dc, *dc_out;   // the live table, and the copy callers_frame logs from outside the lock
static int dc_n, dc_over;
static uint64_t dc_since_ns;
static PlatMutex dc_lock = PLAT_MUTEX_INIT;

void test_draw_caller(const uint64_t lr[3], int32_t count, int32_t inst) {
    if (inst == 1) count = 0;   // single draws are tallied by call site alone
    uint64_t h = (lr[0] ^ lr[1] * 31 ^ lr[2] * 961 ^ (uint64_t)(uint32_t)count << 40) * 0x9E3779B97F4A7C15ull;
    plat_mutex_lock(&dc_lock);
    DcEnt *e = NULL;
    for (unsigned i = (unsigned)(h >> (64 - DC_BITS)), k = 0; k < DC_CAP; k++, i = (i + 1) & (DC_CAP - 1)) {
        DcEnt *t = &dc[i];
        if (!t->calls) {   // a free slot: the site is new
            if (dc_n * 4 >= DC_CAP * 3) break;   // kept at most 3/4 full, so a probe stays short
            *t = (DcEnt){{lr[0], lr[1], lr[2]}, count, 0, 0, inst, inst};
            dc_n++;
            e = t;
            break;
        }
        if (t->lr[0] == lr[0] && t->lr[1] == lr[1] && t->lr[2] == lr[2] && t->count == count) {
            e = t;
            break;
        }
    }
    if (e) {
        e->calls++;
        if (inst > 0) e->inst += (uint64_t)inst;
        if (inst < e->imin) e->imin = inst;
        if (inst > e->imax) e->imax = inst;
    } else {
        dc_over++;
    }
    plat_mutex_unlock(&dc_lock);
}

// Every frame on the guest render thread: every 5 s the table is copied and cleared under the lock, then logged
// without it, so the recording threads never wait for the log.
static void callers_frame(uint64_t frame) {
    (void)frame;
    uint64_t now = plat_now_ns();
    if (!dc_since_ns) dc_since_ns = now;
    if (now - dc_since_ns < DC_EVERY_NS) return;
    dc_since_ns = now;
    int n = 0, over;
    plat_mutex_lock(&dc_lock);
    for (int i = 0; i < DC_CAP; i++)
        if (dc[i].calls) dc_out[n++] = dc[i];
    memset(dc, 0, sizeof *dc * DC_CAP);
    over = dc_over;
    dc_n = dc_over = 0;
    plat_mutex_unlock(&dc_lock);
    if (over) rt_log("draw callers: %d call sites in the last 5 s (the table was full: %d draws left out)", n, over);
    else rt_log("draw callers: %d call sites in the last 5 s", n);
    for (int i = 0; i < n; i++) {
        char s[3][96];
        for (int k = 0; k < 3; k++) {
            if (dc_out[i].lr[k]) ldr_describe(dc_out[i].lr[k], s[k], sizeof s[k]);
            else snprintf(s[k], sizeof s[k], "-");
        }
        const DcEnt *e = &dc_out[i];
        unsigned long long calls = e->calls;
        if (e->imax < 0)
            rt_log("draw callers: %s <- %s <- %s | indirect | calls %llu", s[0], s[1], s[2], calls);
        else if (!e->count)
            rt_log("draw callers: %s <- %s <- %s | single draws | calls %llu", s[0], s[1], s[2], calls);
        else
            rt_log("draw callers: %s <- %s <- %s | count %d | calls %llu inst %llu (%d..%d per call)", s[0], s[1], s[2],
                   e->count, calls, (unsigned long long)e->inst, e->imin, e->imax);
    }
}

static void callers_init(void) {
    if (!test_key_set("XCX_DRAW_CALLERS")) return;   // unset, empty or "0": off
    const char *e = test_key("XCX_DRAW_CALLERS");
    if (strcmp(e, "1") && strcmp(e, "2")) {
        rt_log("draw callers: XCX_DRAW_CALLERS=%.20s is not 1 or 2: off", e);
        return;
    }
    if (!(dc = calloc(DC_CAP, sizeof *dc)) || !(dc_out = calloc(DC_CAP, sizeof *dc_out)))
        rt_fatal("draw callers: out of memory");
    g_test_draw_callers = *e - '0';
    test_hooks_on_frame(callers_frame);
    rt_log("draw callers: on (%s), the table every 5 s", g_test_draw_callers == 2 ? "every draw" : "instanced draws");
}

// ---- plan line framedump
static int line_framedump(const char *args, uint64_t frame) {
    (void)args, (void)frame;
    if (!vk_dump_capture_request()) rt_log("menu: test framedump: not done: it needs XCX_DUMP_HOTKEY=1 (see the vk_dump lines at start-up)");
    else rt_log("menu: test framedump: asked for");
    return 0;
}

void test_draw_init(void) {
    hide_init();
    callers_init();
    test_plan_op("framedump", line_framedump);
}
