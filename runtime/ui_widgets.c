// Shared helpers for calling XCX DE 2.0.0's native layout widgets from entry hooks (see ui_widgets.h).
#include "ui_widgets.h"

#include "cpu.h"
#include "host.h"

#define UI_MAIN 0x7000000000ull

enum {
    UI_F_FIND_CHILD = 0x55f16c,   // (layout_handle, child_path) -> widget
    UI_F_HANDLE_VIS = 0x560464,   // (layout_handle, show) -> part visibility or layout virtual +0x20
    UI_F_AS_TEXT    = 0x915110,   // (widget) -> text_widget or 0
    UI_F_SET_TEXT   = 0x91720c,   // (text_widget, utf8)
};

// Transparent nested guest call preserving complete Cpu state, guest FPCR/FPSR, and nested host_depth.
static uint64_t ui_call(Cpu *c, uint64_t fn, int n, uint64_t a0, uint64_t a1) {
    if (!c || !fn) return 0;

    int *depth = (kern_host_track && c->thread) ? kern_host_depth(c->thread) : NULL;
    if (depth) {
        int prev = __atomic_load_n(depth, __ATOMIC_RELAXED);
        __atomic_store_n(depth, prev + 1, __ATOMIC_RELAXED);
    }

    Cpu saved = *c;
    uint64_t fpcr = rt_get_fpcr();
    uint64_t fpsr = rt_get_fpsr();

    uint64_t result = 0;
    switch (n) {
    case 1: result = rt_call(c, fn, 1, a0); break;
    case 2: result = rt_call(c, fn, 2, a0, a1); break;
    default: break;
    }

    *c = saved;
    rt_set_fpcr(fpcr);
    rt_set_fpsr(fpsr);
    rt_fpcr_sync(c);

    if (depth) {
        int next = __atomic_load_n(depth, __ATOMIC_RELAXED) - 1;
        __atomic_store_n(depth, next, __ATOMIC_RELAXED);
        if (next == 0 && kern_preempt_pending(c->thread)) kern_host_left(c->thread);
    }
    return result;
}

uint64_t ui_find_text(Cpu *c, uint64_t handle, const char *path) {
    if (!c || !handle || !path) return 0;
    uint64_t pane = ui_call(c, UI_MAIN + UI_F_FIND_CHILD, 2, handle, (uint64_t)(uintptr_t)path);
    if (!pane) return 0;
    return ui_call(c, UI_MAIN + UI_F_AS_TEXT, 1, pane, 0);
}

void ui_text_set(Cpu *c, uint64_t widget, const char *utf8) {
    if (!c || !widget || !utf8) return;
    (void)ui_call(c, UI_MAIN + UI_F_SET_TEXT, 2, widget, (uint64_t)(uintptr_t)utf8);
}

void ui_pane_set_visible(Cpu *c, uint64_t pane, int show) {
    if (!c || !pane) return;
    uint64_t vt = LD64(pane);
    if (!vt) return;
    uint64_t fn = LD64(vt + 0x20);
    if (!fn) return;
    (void)ui_call(c, fn, 2, pane, show ? 1ull : 0ull);
}

void ui_handle_set_visible(Cpu *c, uint64_t handle, int show) {
    if (!c || !handle) return;
    (void)ui_call(c, UI_MAIN + UI_F_HANDLE_VIS, 2, handle, show ? 1ull : 0ull);
}
