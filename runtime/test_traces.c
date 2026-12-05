// Test hooks: the debug traces' plan lines (docs/testing.md, "Debug traces").
//
// fnrec <label> start|stop: while on, every lifted game function's entry is counted. FN_ENTER (cpu.h) already calls
// fnprof_hit (main.c) while g_fnprof is set; nothing else in the runtime sets that flag, and fnprof_hit forwards to
// test_fnrec_hit here. So fnrec adds nothing to the lifted code: off, every function entry pays only FN_ENTER's
// predicted-not-taken test of g_fnprof. The table (32 MiB, and a 4 MiB list of the slots in use, allocated at the
// first start and kept for the run) is open addressing on the function's address: calls,
// the first caller (lr), the first x0 and the order of first calls. stop writes fnrec-<label>.txt to
// XCX_MENU_TEST_DIR. Two windows (idle, then an action) compared show the functions the action ran. While on, every
// function entry takes a hash and an atomic add, which slows the game a lot: keep windows to a second or two.
//
// watch <hex address>|alias+<hex offset>|main+<hex offset>: the XCX_WATCH write watchpoint (main.c), armed on an
// address found while running (Windows only; one watchpoint per run).
//
// XCX_ROMFS_TRACE: the paths the game looks up (below).
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "host.h"
#include "platform/platform.h"
#include "test_hooks.h"

enum { FN_BITS = 20, FN_SLOTS = 1 << FN_BITS, FN_PROBES = 64 };
typedef struct { uint64_t addr, lr, x0; uint32_t n, seq; } FnSlot;   // seq: the order of the first call (from 1)
static FnSlot *fn_tab;
static uint32_t *fn_order;   // fn_order[seq - 1]: the slot of the seq-th function, so stop and start visit only those
static uint32_t fn_seq;
static unsigned long long fn_full;   // entries that found no slot within FN_PROBES
extern volatile int g_fnprof;

// main.c fnprof_hit, from FN_ENTER on any guest thread while g_fnprof is set (only between fnrec start and stop).
void test_fnrec_hit(uint64_t addr, uint64_t lr, uint64_t x0) {
    FnSlot *t = __atomic_load_n(&fn_tab, __ATOMIC_ACQUIRE);
    if (!t) return;   // (g_fnprof is set only once the table is there; kept as a guard)
    uint64_t h = (addr * 0x9E3779B97F4A7C15ull) >> (64 - FN_BITS);
    for (int k = 0; k < FN_PROBES; k++) {
        uint32_t i = (uint32_t)((h + (uint64_t)k) & (FN_SLOTS - 1));
        FnSlot *s = &t[i];
        uint64_t cur = __atomic_load_n(&s->addr, __ATOMIC_RELAXED);
        if (!cur) {
            if (__atomic_compare_exchange_n(&s->addr, &cur, addr, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
                // one seq per claimed slot, so seq never passes FN_SLOTS
                s->lr = lr, s->x0 = x0, s->seq = __atomic_add_fetch(&fn_seq, 1, __ATOMIC_RELAXED);
                fn_order[s->seq - 1] = i;
                __atomic_fetch_add(&s->n, 1, __ATOMIC_RELAXED);
                return;
            }
            // another thread took the slot first: cur is its address now
        }
        if (cur == addr) {
            __atomic_fetch_add(&s->n, 1, __ATOMIC_RELAXED);
            return;
        }
    }
    __atomic_fetch_add(&fn_full, 1, __ATOMIC_RELAXED);
}

static int label_ok(const char *s) {
    if (!*s || strlen(s) > 48) return 0;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '-' || *s == '_'))
            return 0;
    return 1;
}

// "<module>+0x<offset>" for an address in one of the game's modules (main, subsdk0, sdk), else the address.
static const char *where(uint64_t a, char *buf, size_t n) {
    for (int i = 0; i < ldr_count(); i++) {
        const RtLoaded *m = ldr_module(i);
        if (a >= m->base && a - m->base < m->size) {
            snprintf(buf, n, "%s+%#llx", m->name, (unsigned long long)(a - m->base));
            return buf;
        }
    }
    snprintf(buf, n, "%#llx", (unsigned long long)a);
    return buf;
}

static void fnrec_write(const char *label) {
    const char *dir = cfg_get("XCX_MENU_TEST_DIR");
    char path[1200];
    snprintf(path, sizeof path, "%s/fnrec-%s.txt", dir && *dir ? dir : ".", label);
    FILE *f = fopen(path, "w");
    if (!f) {
        rt_log("fnrec %s: cannot write %s", label, path);
        return;
    }
    uint32_t n = fn_seq;
    for (uint32_t k = 0; k < n; k++) {   // in the order of the first calls
        const FnSlot *s = &fn_tab[fn_order[k]];
        if (s->seq != k + 1 || !s->addr) continue;   // a late claim whose list entry was not stored yet
        char at[48], lr[48];
        fprintf(f, "%s %u lr %s x0 %#llx seq %u\n", where(s->addr, at, sizeof at), s->n, where(s->lr, lr, sizeof lr),
                (unsigned long long)s->x0, s->seq);
    }
    fclose(f);
    unsigned long long full = __atomic_load_n(&fn_full, __ATOMIC_RELAXED);
    if (full) rt_log("fnrec %s: off, %u functions written to %s (%llu calls found the table full)", label, n, path, full);
    else rt_log("fnrec %s: off, %u functions written to %s", label, n, path);
}

// fnrec <label> start|stop. Plan lines run in the present; stop turns the flag off, waits 3 frames for calls already
// inside test_fnrec_hit to finish, then writes the table. A call that still lands later (a thread descheduled that
// long) can only miscount or leave out its function: the table is never freed, so it writes nothing out of bounds.
// A window with no stop stays on until the run ends (the game stays slow, nothing is written).
static int line_fnrec(const char *a, uint64_t frame) {
    static char on_label[64];   // the window that is on ("" none)
    static uint64_t stop_at;     // stop: the frame the table is written at (0 none pending)
    char label[64] = "", what[16] = "";
    if (stop_at) {
        if (frame < stop_at) return -1;
        fnrec_write(on_label);
        on_label[0] = 0, stop_at = 0;
        return 0;
    }
    if (sscanf(a, "%63s %15s", label, what) != 2 || !label_ok(label) || (strcmp(what, "start") && strcmp(what, "stop"))) {
        rt_log("fnrec: expected 'fnrec <label> start|stop' (label: letters, digits, - and _, up to 48): %s", a);
        return 0;
    }
    if (!strcmp(what, "start")) {
        if (on_label[0]) {
            rt_log("fnrec %s: not started, %s is on", label, on_label);
            return 0;
        }
        if (!fn_tab) {
            FnSlot *t = calloc(FN_SLOTS, sizeof *t);
            fn_order = calloc(FN_SLOTS, sizeof *fn_order);
            if (!t || !fn_order) {
                free(t), free(fn_order), fn_order = NULL;
                rt_log("fnrec %s: no memory for the table", label);
                return 0;
            }
            __atomic_store_n(&fn_tab, t, __ATOMIC_RELEASE);
        } else {   // nothing writes the table: the flag is off since the last stop
            for (uint32_t k = 0; k < fn_seq; k++) memset(&fn_tab[fn_order[k]], 0, sizeof *fn_tab);
        }
        fn_seq = 0, fn_full = 0;
        snprintf(on_label, sizeof on_label, "%s", label);
        __atomic_store_n(&g_fnprof, 1, __ATOMIC_RELEASE);
        rt_log("fnrec %s: on", label);
        return 0;
    }
    if (strcmp(label, on_label)) {
        rt_log("fnrec %s: not on%s%s", label, on_label[0] ? "; on is " : "", on_label);
        return 0;
    }
    __atomic_store_n(&g_fnprof, 0, __ATOMIC_RELEASE);
    stop_at = frame + 3;
    return -1;
}

// ---- XCX_ROMFS_TRACE=1 (a test hook, docs/testing.md "Debug traces"): every distinct path the archive looks up, once
// each, with the milliseconds since the first one, to romfs-trace.txt in XCX_MENU_TEST_DIR (default: the current
// folder). Lookups, whole-file reads and streamed reads all pass romfs_mod_declines, so this lists what the game asks
// for whether or not a mod has it. XCX_ROMFS_TRACE_STACK=<text>: for paths containing that text, the guest call chain
// that looked the file up as well. Reached only behind TEST_HOOKS_ON(), from romfs_mods.c romfs_mod_declines on the
// thread that looks the file up. The text is matched against the path as the archive keys it: lower case, with /.
#define TRACE_SLOTS 131072   // 1 MB of hashes, allocated when the trace starts; at most half of it is used
static PlatMutex trace_lock = PLAT_MUTEX_INIT;
static int trace_state;      // 0 not looked up, 1 on, -1 off
static FILE *trace_file;
static uint64_t *trace_seen;   // FNV-1a hashes of the logged paths, open addressing; 0 = empty
static uint64_t trace_t0;
static unsigned trace_count;
static char trace_stack[128];

// Under trace_lock, once. trace_state stays 0 until it is decided, so a lookup on another thread meanwhile waits for
// the lock instead of finding the trace off.
static void trace_start(void) {
    int on = -1;
    const char *dir = cfg_get("XCX_MENU_TEST_DIR"), *st = test_key("XCX_ROMFS_TRACE_STACK");
    char p[1200];
    snprintf(p, sizeof p, "%s/romfs-trace.txt", dir && *dir ? dir : ".");
    if (!test_key_set("XCX_ROMFS_TRACE")) {
        if (st && *st) rt_log("romfs trace: XCX_ROMFS_TRACE_STACK without XCX_ROMFS_TRACE: no trace");
    } else if (st && strlen(st) >= sizeof trace_stack) {
        rt_log("romfs trace: XCX_ROMFS_TRACE_STACK is longer than %d characters: no trace", (int)sizeof trace_stack - 1);
    } else if (!(trace_seen = calloc(TRACE_SLOTS, sizeof *trace_seen))) {
        rt_log("romfs trace: no memory for its table: no trace");
    } else if (!(trace_file = fopen(p, "w"))) {
        free(trace_seen);
        trace_seen = NULL;
        rt_log("romfs trace: cannot write %s: no trace", p);
    } else {
        size_t i = 0;
        for (; st && st[i]; i++) trace_stack[i] = st[i] == '\\' ? '/' : (char)tolower((unsigned char)st[i]);
        trace_stack[i] = 0;
        trace_t0 = plat_now_ms();
        rt_log("romfs trace: writing %s%s%s", p, trace_stack[0] ? ", call chains for paths with " : "", trace_stack);
        on = 1;
    }
    __atomic_store_n(&trace_state, on, __ATOMIC_RELEASE);
}

void test_romfs_trace(const char *key) {
    if (__atomic_load_n(&trace_state, __ATOMIC_ACQUIRE) < 0) return;
    plat_mutex_lock(&trace_lock);
    if (!trace_state) trace_start();
    if (trace_state > 0 && trace_count < TRACE_SLOTS / 2) {
        uint64_t h = 1469598103934665603ull;
        for (const char *s = key; *s; s++) h = (h ^ (unsigned char)*s) * 1099511628211ull;
        if (!h) h = 1;
        size_t i = h & (TRACE_SLOTS - 1);
        while (trace_seen[i] && trace_seen[i] != h) i = (i + 1) & (TRACE_SLOTS - 1);
        if (!trace_seen[i]) {
            trace_seen[i] = h;
            if (++trace_count == TRACE_SLOTS / 2)
                rt_log("romfs trace: %u paths, the most it keeps: the rest are not written", trace_count);
            fprintf(trace_file, "%8llu %s\n", (unsigned long long)(plat_now_ms() - trace_t0), key);
            Cpu *c = trace_stack[0] && strstr(key, trace_stack) ? kern_cpu() : NULL;
            if (c) {
                char d[160];
                fprintf(trace_file, "         lr %s\n", ldr_describe(c->x[30], d, sizeof d));
                uint64_t fp = c->x[29];
                for (int n = 0; n < 16 && fp && !(fp & 7); n++) {
                    uint64_t fr[2];   // the caller's frame pointer, then the return address
                    if (!plat_mem_read(fp, fr, sizeof fr)) break;
                    fprintf(trace_file, "         frame %2d %s\n", n, ldr_describe(fr[1], d, sizeof d));
                    if (fr[0] <= fp || fr[0] - fp > (64u << 20)) break;
                    fp = fr[0];
                }
            }
            fflush(trace_file);   // each path as it comes: the trace matters most when the run then crashes
        }
    }
    plat_mutex_unlock(&trace_lock);
}

static int line_watch(const char *a, uint64_t frame) {
    (void)frame;
    while (*a == ' ') a++;
#ifdef _WIN32
    rt_watch_arm(a);
#else
    rt_log("watch: Windows only; %s not watched", a);
#endif
    return 0;
}

void test_traces_init(void) {
    test_plan_op("fnrec", line_fnrec);
    test_plan_op("watch", line_watch);
}
