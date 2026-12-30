// Host unit test for runtime/ui_widgets.c: complete Cpu/FP preservation, nested host_depth
// accounting, null/missing-pane guards, and virtual visibility dispatch. No game files required.
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cpu.h"
#include "host.h"
#include "ui_widgets.h"

#define MAIN 0x7000000000ull
#define F_FIND_CHILD (MAIN + 0x55f16c)
#define F_HANDLE_VIS (MAIN + 0x560464)
#define F_AS_TEXT    (MAIN + 0x915110)
#define F_SET_TEXT   (MAIN + 0x91720c)
#define F_VIS_FN     (MAIN + 0x999900)

int kern_host_track;
static int host_left_calls;
static void *host_left_last;
void kern_host_left(void *thread) { host_left_calls++; host_left_last = thread; }

typedef struct {
    uint64_t fn, a0, a1, a2;
    int n;
    int depth_during;
} CallRec;

static CallRec calls[16];
static int ncalls;
static uint64_t next_find_ret;
static uint64_t next_as_text_ret;
static int trigger_nested;

uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    CallRec *rec = &calls[ncalls++];
    memset(rec, 0, sizeof *rec);
    rec->fn = fn;
    rec->n = n;
    va_list ap;
    va_start(ap, n);
    if (n > 0) rec->a0 = va_arg(ap, uint64_t);
    if (n > 1) rec->a1 = va_arg(ap, uint64_t);
    if (n > 2) rec->a2 = va_arg(ap, uint64_t);
    va_end(ap);
    rec->depth_during = c->thread ? *kern_host_depth(c->thread) : -1;

    if (trigger_nested && fn == F_SET_TEXT) {
        trigger_nested = 0;
        ui_text_set(c, 0x33330000ull, "inner_str");
    }

    // Aggressively clobber every register, SIMD lane, flags, SP, and guest FP control (MXCSR rounding/FTZ on x86-64).
    for (int i = 0; i < 31; i++) c->x[i] = 0xdead00000000ull | (uint64_t)i;
    c->sp = 0xbad00000ull;
    c->nzcv = 0xf0000000u;
    c->fpcr = 0x01000000u;   // FZ=1, RN -> changes host MXCSR rounding/FTZ controls on x86-64
    c->fpsr = 0x0000001fu;
    rt_set_fpcr(c->fpcr);
    rt_set_fpsr(c->fpsr);
    rt_fpcr_sync(c);
    for (int i = 0; i < 32; i++) c->v[i] = ((__uint128_t)0xbaad << 64) | (uint64_t)i;

    if (fn == F_FIND_CHILD) return next_find_ret;
    if (fn == F_AS_TEXT) return next_as_text_ret;
    return 0x12345678ull;
}

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static Cpu make_cpu(void *thread) {
    Cpu c;
    memset(&c, 0, sizeof c);
    for (int i = 0; i < 31; i++) c.x[i] = 0x111100000000ull | (uint64_t)i;
    c.sp = 0x7fff123400ull;
    c.nzcv = 0x60000000u;
    c.fpcr = 0x02000000u;
    c.fpsr = 0x00000004u;
    for (int i = 0; i < 32; i++) c.v[i] = ((__uint128_t)(0x5500 + i) << 64) | (uint64_t)(0xaa00 + i);
    c.thread = thread;
    rt_fpcr_sync(&c);
    return c;
}

int main(void) {
    // 1. Full Cpu + FP preservation and return value survival on ui_find_text
    int fake_thread[2] = {0, 0};   // [0] = preempt_pending, [1] = host_depth
    kern_host_track = 1;
    Cpu c = make_cpu(fake_thread);
    rt_set_fpcr(c.fpcr);
    rt_set_fpsr(c.fpsr);
    rt_fpcr_sync(&c);
#if defined(__x86_64__) || defined(_M_X64)
    unsigned int mxcsr_before = _mm_getcsr();
#endif
    uint64_t fpcr_before = rt_get_fpcr();
    uint64_t fpsr_before = rt_get_fpsr();
    Cpu snap = c;
    ncalls = 0;
    next_find_ret = 0x90001000ull;
    next_as_text_ret = 0x90002000ull;
    const char *path = "rect_TextTitle";
    uint64_t got = ui_find_text(&c, 0x80001000ull, path);
    CHECK(got == 0x90002000ull, "ui_find_text returned 0x%llx", (unsigned long long)got);
    CHECK(ncalls == 2 && calls[0].fn == F_FIND_CHILD && calls[1].fn == F_AS_TEXT, "expected 2 calls, got %d", ncalls);
    CHECK(calls[0].n == 2 && calls[0].a0 == 0x80001000ull && calls[0].a1 == (uint64_t)(uintptr_t)path, "find args mismatch");
    CHECK(calls[1].n == 1 && calls[1].a0 == 0x90001000ull, "as_text arg mismatch");
    CHECK(calls[0].depth_during == 1 && calls[1].depth_during == 1, "host_depth during call");
    CHECK(fake_thread[1] == 0 && host_left_calls == 0, "depth balanced without pending preempt");
    CHECK(memcmp(&c, &snap, sizeof c) == 0, "complete Cpu state must be restored byte-for-byte");
    CHECK(rt_get_fpcr() == fpcr_before && rt_get_fpsr() == fpsr_before, "host FPCR/FPSR must be restored");
#if defined(__x86_64__) || defined(_M_X64)
    // On x86-64, rt_fpcr_sync restores MXCSR rounding and flush-to-zero controls (guest FPCR/FPSR), not sticky exception flags.
    CHECK(_mm_getcsr() == mxcsr_before, "host MXCSR rounding/FTZ must be restored (got 0x%x want 0x%x)", _mm_getcsr(), mxcsr_before);
#endif

    // 2. Missing pane stops before F_AS_TEXT; wrong widget type returns 0
    ncalls = 0;
    next_find_ret = 0;
    CHECK(ui_find_text(&c, 0x80001000ull, path) == 0 && ncalls == 1, "missing pane must not call F_AS_TEXT");
    ncalls = 0;
    next_find_ret = 0x90001000ull;
    next_as_text_ret = 0;
    CHECK(ui_find_text(&c, 0x80001000ull, path) == 0 && ncalls == 2, "non-text widget returns 0");

    // 3. Pending preemption notifies kern_host_left ONLY on outermost 1 -> 0 transition
    fake_thread[0] = 1;   // preempt pending
    fake_thread[1] = 2;   // already nested inside outer host scope
    host_left_calls = 0;
    ncalls = 0;
    const char *hello = "hello";
    ui_text_set(&c, 0x90002000ull, hello);
    CHECK(ncalls == 1 && calls[0].fn == F_SET_TEXT && calls[0].n == 2 &&
          calls[0].a0 == 0x90002000ull && calls[0].a1 == (uint64_t)(uintptr_t)hello,
          "ui_text_set ABI forwarding mismatch");
    CHECK(calls[0].depth_during == 3 && fake_thread[1] == 2 && host_left_calls == 0,
          "nested depth must not trigger kern_host_left");

    fake_thread[1] = 0;
    trigger_nested = 1;
    ncalls = 0;
    host_left_calls = 0;
    ui_text_set(&c, 0x90002000ull, "outer");
    CHECK(ncalls == 2 && calls[0].depth_during == 1 && calls[1].depth_during == 2,
          "nested call depths: %d, %d", calls[0].depth_during, calls[1].depth_during);
    CHECK(calls[1].fn == F_SET_TEXT && calls[1].n == 2 && calls[1].a0 == 0x33330000ull &&
          !strcmp((const char *)(uintptr_t)calls[1].a1, "inner_str"),
          "nested ui_text_set forwarding mismatch");
    CHECK(fake_thread[1] == 0 && host_left_calls == 1 && host_left_last == fake_thread,
          "outermost exit triggers kern_host_left once (got %d)", host_left_calls);

    // 4. kern_host_track == 0 and c.thread == NULL must not touch depth; verify exact forwarding
    kern_host_track = 0;
    fake_thread[0] = 1;
    fake_thread[1] = 0;
    host_left_calls = 0;
    ncalls = 0;
    const char *ok_str = "ok";
    ui_text_set(&c, 0x90002000ull, ok_str);
    CHECK(ncalls == 1 && calls[0].fn == F_SET_TEXT && calls[0].n == 2 &&
          calls[0].a0 == 0x90002000ull && calls[0].a1 == (uint64_t)(uintptr_t)ok_str &&
          calls[0].depth_during == 0 && host_left_calls == 0,
          "ui_text_set ABI forwarding or disabled tracking mismatch");

    kern_host_track = 1;
    Cpu c_null = make_cpu(NULL);
    Cpu snap_null = c_null;
    ncalls = 0;
    ui_text_set(&c_null, 0x90002000ull, "no_thread");
    CHECK(ncalls == 1 && memcmp(&c_null, &snap_null, sizeof c_null) == 0, "null thread safe");

    // 5. ui_pane_set_visible virtual +0x20 dispatch & null guards (null vtable and null slot)
    uint64_t vtable[8] = {0};
    vtable[4] = F_VIS_FN;   // +0x20
    uint64_t pane_obj[2] = {(uint64_t)(uintptr_t)vtable, 0};
    ncalls = 0;
    ui_pane_set_visible(&c, (uint64_t)(uintptr_t)pane_obj, 5);
    CHECK(ncalls == 1 && calls[0].fn == F_VIS_FN && calls[0].n == 2 &&
          calls[0].a0 == (uint64_t)(uintptr_t)pane_obj && calls[0].a1 == 1,
          "visible non-zero normalized to 1");
    ncalls = 0;
    ui_pane_set_visible(&c, (uint64_t)(uintptr_t)pane_obj, 0);
    CHECK(ncalls == 1 && calls[0].n == 2 && calls[0].a1 == 0, "hide passes 0");
    vtable[4] = 0;
    ncalls = 0;
    ui_pane_set_visible(&c, (uint64_t)(uintptr_t)pane_obj, 1);
    CHECK(ncalls == 0, "null virtual slot at vtable+0x20 must no-op");
    pane_obj[0] = 0;
    ncalls = 0;
    ui_pane_set_visible(&c, (uint64_t)(uintptr_t)pane_obj, 1);
    CHECK(ncalls == 0, "null vtable must no-op");

    // 5b. ui_handle_set_visible layout-handle dispatch (main+0x560464) & full preservation
    ncalls = 0;
    ui_handle_set_visible(&c, 0x80001000ull, 5);
    CHECK(ncalls == 1 && calls[0].fn == F_HANDLE_VIS && calls[0].n == 2 &&
          calls[0].a0 == 0x80001000ull && calls[0].a1 == 1,
          "handle visible non-zero normalized to 1");
    CHECK(memcmp(&c, &snap, sizeof c) == 0, "ui_handle_set_visible must restore full Cpu");
    ncalls = 0;
    ui_handle_set_visible(&c, 0x80001000ull, 0);
    CHECK(ncalls == 1 && calls[0].fn == F_HANDLE_VIS && calls[0].n == 2 &&
          calls[0].a0 == 0x80001000ull && calls[0].a1 == 0,
          "handle hide passes 0");

    // 6. Null argument guards across all 4 functions
    ncalls = 0;
    CHECK(ui_find_text(NULL, 1, "a") == 0 && ui_find_text(&c, 0, "a") == 0 && ui_find_text(&c, 1, NULL) == 0, "find guards");
    ui_text_set(NULL, 1, "a");
    ui_text_set(&c, 0, "a");
    ui_text_set(&c, 1, NULL);
    ui_pane_set_visible(NULL, 1, 1);
    ui_pane_set_visible(&c, 0, 1);
    ui_handle_set_visible(NULL, 1, 1);
    ui_handle_set_visible(&c, 0, 1);
    CHECK(ncalls == 0, "null guards emitted %d unexpected calls", ncalls);

    if (fails) return 1;
    puts("ui_widgets: Cpu/FP preservation, nested host_depth, visibility, and null guards OK");
    return 0;
}
