// Test hook (test_hooks.h, docs/testing.md): the perf stepper. Steps one live setting through a list of values while
// the perf log (ui/menu.cpp perf_log_tick) writes its line a second, so a measurement run needs no hand in the F1 menu.
// Its keys come from the environment, as every test key does (cfg_rows/test_perf.inc):
//
//   XCX_PERF_STEP_SETTING=object_lod_range   the setting stepped: one the menu marks live (CfgMeta live)
//   XCX_PERF_STEP_VALUES=0,100,300,1000      its values in order (commas or spaces, up to 32)
//   XCX_PERF_STEP_SECS=70                    seconds per value (default 60, at least 5)
//   XCX_PERF_STEP_SETTLE=5                   seconds after each step the report leaves out (models streaming in)
//   XCX_PERF_STEP_DIR=<folder>               where reports go: default perf-runs in the log folder
//   XCX_PERF_STEP_AUTOSTART=20               start the run by itself this many seconds after the game is first
//                                            in the world (test_world_loaded: the save has loaded; the run's clock
//                                            starts at the first frame, so it cannot tell); once a process
//   XCX_PERF_STEP_QUIT=1                     quit the game when a run ends, after its report (unattended runs)
//   XCX_PERF_STEP_SHOTS=1                    the run saves the last frame of each value, full size, beside the
//                                            report: perf-shot-<start>-<setting>-<i>-<value>.png (before/after pictures)
//   plan line "perfstep start|stop"          start the run, or end the one that is on (the plan goes on once done)
//   plan line "perfstep wait [<s>]"          hold the plan until no run is on or to come (at most s seconds)
//   plan line "perf <label> [n]"             log the frame times of the last n frames (default 30): avg, p99, max
//
// A run sets each value with cfg_set as the menu does (the setting's own update code picks it up at the next present),
// and for object_lod_range sets object_lod_mode to fixed so Auto does not move the range under the measurement; the
// perf log is on while the run is (menu.cpp perf_log_wanted). At the end each setting the run changed goes back to what
// it was, unless something else changed it during the run (logged), and cfg_save writes the settings file (XCX_INI;
// without it the hooks hold every write, cfg.c cfg_hold_saves), so the run's own settings end as they started.
//
// The log gets "perflog: run start ...", "perflog: mark step i/n key=value" at each step, and "perflog: run end ...".
// At the end the run's perflog lines and a row per value go to perf-run-<date>-<time>-<setting>.txt, compared with the
// newest earlier report of the same setting, values and times when there is one; the table goes to the log too
// ("perfrun: ...").
#include "cfg.h"
#include "host.h"
#include "perfmon.h"
#include "platform/platform.h"
#include "test_hooks.h"
#include "sysinfo.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define STEP_MAX 32
#define RUN_MAX_S 14400    // the longest run: four hours (values times seconds per value)
#define SAMPLE_MAX (RUN_MAX_S + 4 * STEP_MAX)   // a perflog line a second, and a few over at each step
#define STALL_MS 250.0f    // a second whose worst frame is longer is left out (loading, a menu, alt-tab)
#define HITCH_MS 20.0f
#define LINE_MAX 640       // a perflog line (ui/menu.cpp perf_log_tick)
#define LINE_WAIT_S 10     // how long "perfstep start" and "stop" wait for perf_step_frame to act

typedef struct { float fps, avg, p99, max, gpu, replay, cpug, gpul, vram; int step; } Sample;

typedef struct {   // a setting the run changes, and how to put it back
    char name[64], was[64];
    char set_to[32];   // the value the run set last: put back only while the setting still has it
    int had;       // 1: it had a value (cfg_is_set); 0: unset, so it is reset at the end
    int used;
} Saved;

static PlatMutex lock = PLAT_MUTEX_INIT;   // run, samples and lines: the present thread steps, the menu thread samples
static struct {
    int on, idx, n, settle;
    int closing;                           // the value's picture is asked for: no more samples until the next step
    char setting[64], key[64];             // "XCX_OBJECT_LOD_RANGE", "object_lod_range"
    char values[STEP_MAX][32], list[STEP_MAX * 32];   // list: the values joined with commas
    double secs;
    uint64_t step_at;
    struct tm started;
    Saved saved[2];                        // the setting, object_lod_mode
} run;
static Sample *samples;
static int n_samples;
static char *lines;
static size_t lines_n, lines_cap;          // lines_cap: reserved at start for the whole run
static int lines_dropped;                  // perflog lines past lines_cap (the report says how many)
static float *scratch;                     // SAMPLE_MAX floats for the report's medians
static int autostarted;                    // XCX_PERF_STEP_AUTOSTART: 0 still to come, 2 starting, 1 done or withdrawn
static int busy;                           // 1 while perf_step_frame ends a run on its own (the last value's end):
                                           // plan lines wait for it as for a request in state 3
static int asked;                          // a plan line's request: 1 start, 2 stop; 3 while perf_step_frame acts on
                                           // one (start or finish running); 0 once it has
static double autostart_s = -1;            // XCX_PERF_STEP_AUTOSTART, read once at start-up; -1 unset
static int quit_after, shots;              // XCX_PERF_STEP_QUIT, XCX_PERF_STEP_SHOTS
static char shot_path[1600];               // the picture of the value now ending (test_hooks_shot)
static int shot_asked;                     // that picture was asked for at the last present: the step comes now
static uint64_t world_at;                  // plat_now_ns when test_world_loaded first said 1; 0 not yet

static void key_of(const char *name, char *out, size_t n) {
    snprintf(out, n, "%s", strncmp(name, "XCX_", 4) ? name : name + 4);
    for (char *p = out; *p; p++) *p = (char)tolower((unsigned char)*p);
}

static int same_value(const char *name, const char *value) {
    const char *v = cfg_value(name);
    return v && !strcmp(v, value);
}

// Records name's value and sets it to value (NULL: only record; apply_step sets it later). Nothing is set, and so
// nothing put back, when the value is already in effect or the environment sets the key: a cfg_set there would only
// mark the key for cfg_save, which would then write the environment's value into xcx.ini.
static void save_and_set(Saved *s, const char *name, const char *value) {
    snprintf(s->name, sizeof s->name, "%s", name);
    const char *v = cfg_get(name);
    s->had = cfg_is_set(name) && v;
    snprintf(s->was, sizeof s->was, "%s", s->had ? v : "");
    s->used = 0;
    if (!value || cfg_from_env(name) || same_value(name, value)) return;
    cfg_set(name, value);
    snprintf(s->set_to, sizeof s->set_to, "%s", value);
    s->used = 1;
}

static void restore(Saved *s) {
    if (!s->used) return;
    s->used = 0;
    if (!same_value(s->name, s->set_to)) {   // changed during the run (a plan's set, the menu): that change stays
        const char *v = cfg_value(s->name);
        rt_log("perf step: %s was changed during the run (now %s): left as it is", s->name, v ? v : "unset");
        return;
    }
    if (s->had) {
        cfg_set(s->name, s->was);
    } else {
        const char *k = s->name;
        cfg_reset(&k, 1);
    }
}

// 1 when value is one the menu allows for m: one of its "a|b|c" values, a number in its "lo..hi" range, or any text when
// it lists none.
static int allowed(const CfgMeta *m, const char *value) {
    const char *v = m->values;
    if (!v || !*v) return 1;
    const char *dots = strstr(v, "..");
    if (dots) {
        char *end;
        double lo = strtod(v, NULL), hi = strtod(dots + 2, NULL), x;
        if (!memchr(v, '.', (size_t)(dots - v)) && !strchr(dots + 2, '.')) {   // whole-number bounds: read with cfg_int
            long w = strtol(value, &end, 10);
            x = (double)w;
        } else {
            x = strtod(value, &end);
        }
        return end != value && !*end && x >= lo && x <= hi;
    }
    size_t n = strlen(value);
    for (const char *p = v; *p;) {
        size_t l = strcspn(p, "|");
        if (l == n && !strncmp(p, value, n)) return 1;
        p += l + (p[l] == '|');
    }
    return 0;
}

// Test key name as a whole number of seconds, lo to hi: the value, dflt when it is unset, or -1 (with a log line) when it
// is not one.
static long secs_key(const char *name, long dflt, long lo, long hi) {
    const char *text = test_key(name);
    if (!text || !*text) return dflt;
    char *end;
    long v = strtol(text, &end, 10);
    if (end == text || *end || v < lo || v > hi) {
        rt_log("perf step: %s=%s is not a whole number of seconds from %ld to %ld", name, text, lo, hi);
        return -1;
    }
    return v;
}

// Reads the run's keys into run. 0 (and a log line saying why) when the run cannot start. Runs only while no run is on.
static int load_list(void) {
    const char *set = test_key("XCX_PERF_STEP_SETTING"), *vals = test_key("XCX_PERF_STEP_VALUES");
    if (!set || !*set || !vals || !*vals) {
        rt_log("perf step: set XCX_PERF_STEP_SETTING and XCX_PERF_STEP_VALUES in the environment first");
        return 0;
    }
    char name[64];
    snprintf(name, sizeof name, "XCX_%s", strncasecmp(set, "XCX_", 4) ? set : set + 4);
    for (char *p = name; *p; p++) *p = (char)toupper((unsigned char)*p);
    const CfgMeta *m = cfg_meta(name);
    if (!m) {
        rt_log("perf step: %s is not a setting the menu knows", set);
        return 0;
    }
    snprintf(run.setting, sizeof run.setting, "%s", name);
    key_of(name, run.key, sizeof run.key);
    run.n = 0;
    run.list[0] = 0;
    for (const char *p = vals; *p;) {
        size_t l = strcspn(p, ", \t");
        if (l) {
            if (run.n == STEP_MAX) {
                rt_log("perf step: XCX_PERF_STEP_VALUES has more than %d values", STEP_MAX);
                return 0;
            }
            if (l >= sizeof run.values[0]) {
                rt_log("perf step: XCX_PERF_STEP_VALUES: a value longer than %d characters", (int)sizeof run.values[0] - 1);
                return 0;
            }
            snprintf(run.values[run.n], sizeof run.values[0], "%.*s", (int)l, p);
            if (!allowed(m, run.values[run.n])) {
                rt_log("perf step: %s is not a value of %s (%s)", run.values[run.n], set, m->values);
                return 0;
            }
            size_t at = strlen(run.list);
            snprintf(run.list + at, sizeof run.list - at, "%s%s", run.n ? "," : "", run.values[run.n]);
            run.n++;
        }
        p += l;
        p += strspn(p, ", \t");
    }
    if (!run.n) {
        rt_log("perf step: XCX_PERF_STEP_VALUES has no values");
        return 0;
    }
    // A setting read only at start, or one the environment sets, cannot be stepped here. A run whose every value is
    // the one already in effect only measures and labels it (perf_restart.ps1 boots once per value that way).
    int measure_only = 1;
    for (int i = 0; i < run.n; i++) measure_only &= same_value(name, run.values[i]);
    if (!measure_only && !m->live) {   // stepping it in a running game would measure nothing
        rt_log("perf step: %s applies only after a restart, so it cannot be stepped in a running game", set);
        return 0;
    }
    if (!measure_only && cfg_from_env(name)) {
        rt_log("perf step: %s is set by the environment, which cfg_set cannot change", set);
        return 0;
    }
    long sv = secs_key("XCX_PERF_STEP_SECS", 60, 5, RUN_MAX_S), tv = secs_key("XCX_PERF_STEP_SETTLE", -2, 0, RUN_MAX_S);
    if (sv < 0 || tv == -1) return 0;
    // a perflog second counts once it lies wholly past the settle time (rt_perf_step_sample), and the step's last
    // second may be cut by the next step: a step needs settle + 2 seconds for one whole second to measure
    if (tv == -2) tv = sv - 2 < 5 ? sv - 2 : 5;   // unset: 5 s, or less in a shorter step
    if (tv > sv - 2) {
        rt_log("perf step: a settle time of %ld s leaves no whole second of a %ld s step to measure", tv, sv);
        return 0;
    }
    if (run.n * sv > RUN_MAX_S) {
        rt_log("perf step: %d values of %ld s make a run longer than %d s: fewer values or seconds", run.n, sv, RUN_MAX_S);
        return 0;
    }
    run.secs = (double)sv;
    run.settle = (int)tv;
    const char *dir = test_key("XCX_PERF_STEP_DIR");
    if (dir && strlen(dir) > 1000) {
        rt_log("perf step: XCX_PERF_STEP_DIR is longer than 1000 characters");
        return 0;
    }
    if (!strcmp(name, "XCX_OBJECT_LOD_RANGE") && cfg_from_env("XCX_OBJECT_LOD_MODE") && !same_value("XCX_OBJECT_LOD_MODE", "fixed")) {
        rt_log("perf step: XCX_OBJECT_LOD_MODE is set by the environment to %s, so Auto may move the range under the run;"
               " set it to fixed", cfg_value("XCX_OBJECT_LOD_MODE"));
        return 0;
    }
    return 1;
}

// Sets value idx. The caller holds lock and has set run.idx and run.step_at under it (the box and the samples
// read those on the overlay's thread).
static void apply_step(int idx) {
    if (!same_value(run.setting, run.values[idx])) {
        cfg_set(run.setting, run.values[idx]);
        run.saved[0].used = 1;   // changed: put back at the end
    }
    snprintf(run.saved[0].set_to, sizeof run.saved[0].set_to, "%s", run.values[idx]);
    rt_log("perflog: mark step %d/%d %s=%s", idx + 1, run.n, run.key, run.values[idx]);
}

static void next_step(int idx, uint64_t now) {
    plat_mutex_lock(&lock);
    run.idx = idx, run.step_at = now, run.closing = 0;
    plat_mutex_unlock(&lock);
    apply_step(idx);
}

// 1 when the run is on.
static int start(uint64_t now) {
    if (!load_list()) return 0;
    // Everything the run fills is reserved now, so nothing grows while it measures: a perflog line a second, a few
    // more at each step.
    size_t want = ((size_t)(run.n * run.secs) + 4 * STEP_MAX) * (LINE_MAX + 1);
    if (!samples) samples = malloc(sizeof *samples * SAMPLE_MAX);
    if (!scratch) scratch = malloc(sizeof *scratch * SAMPLE_MAX);
    if (lines_cap < want) {
        char *b = realloc(lines, want);
        if (b) lines = b, lines_cap = want;
    }
    if (!samples || !scratch || lines_cap < want) {
        rt_log("perf step: out of memory for the run's samples (%zu bytes of lines)", want);
        return 0;
    }
    plat_mutex_lock(&lock);
    n_samples = 0;
    lines_n = 0;
    lines_dropped = 0;
    plat_mutex_unlock(&lock);
    shot_asked = 0;
    memset(run.saved, 0, sizeof run.saved);
    save_and_set(&run.saved[0], run.setting, NULL);
    if (!strcmp(run.setting, "XCX_OBJECT_LOD_RANGE")) save_and_set(&run.saved[1], "XCX_OBJECT_LOD_MODE", "fixed");
    if (!plat_localtime((int64_t)time(NULL), &run.started)) memset(&run.started, 0, sizeof run.started);
    rt_log("perflog: run start %s values %s secs %.0f settle %d (was %s)", run.key, run.list, run.secs,
           run.settle, run.saved[0].had ? run.saved[0].was : "unset");
    plat_mutex_lock(&lock);
    run.idx = 0, run.step_at = now, run.closing = 0;
    __atomic_store_n(&run.on, 1, __ATOMIC_RELEASE);
    plat_mutex_unlock(&lock);
    apply_step(0);
    __atomic_store_n(&autostarted, 1, __ATOMIC_RELEASE);   // one run a process: no autostart after a plan's run
    return 1;
}

// ---- the report

typedef struct { int secs, hitch; double fps, avg, p99, worst, gpu, replay, cpug, gpul, vram; } Row;

static int cmp_float(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

// The row of value step: its seconds' averages, worst, hitches (seconds with a frame over HITCH_MS) and the median of
// their 99th percentiles (in scratch).
static void row_of(int step, Row *r) {
    float *p99 = scratch;
    memset(r, 0, sizeof *r);
    int n = 0;
    for (int i = 0; i < n_samples; i++) {
        const Sample *s = &samples[i];
        if (s->step != step) continue;
        r->fps += s->fps, r->avg += s->avg, r->gpu += s->gpu, r->replay += s->replay;
        r->cpug += s->cpug, r->gpul += s->gpul, r->vram += s->vram;
        if (s->max > r->worst) r->worst = s->max;
        if (s->max > HITCH_MS) r->hitch++;
        p99[n++] = s->p99;
    }
    r->secs = n;
    if (!n) return;
    r->fps /= n, r->avg /= n, r->gpu /= n, r->replay /= n, r->cpug /= n, r->gpul /= n, r->vram /= n;
    qsort(p99, n, sizeof *p99, cmp_float);
    r->p99 = p99[(n - 1) / 2];
}

typedef struct { char *buf; size_t n, cap; int lost; } Out;   // lost: a piece did not fit in memory
static void put(Out *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(Out *o, const char *fmt, ...) {
    for (;;) {
        va_list ap;
        va_start(ap, fmt);
        int w = vsnprintf(o->buf ? o->buf + o->n : NULL, o->buf ? o->cap - o->n : 0, fmt, ap);
        va_end(ap);
        if (w < 0) return;
        if (o->buf && o->n + (size_t)w < o->cap) {
            o->n += (size_t)w;
            return;
        }
        size_t cap = (o->cap ? o->cap * 2 : 65536) + (size_t)w;
        char *b = realloc(o->buf, cap);
        if (!b) {
            o->lost = 1;
            return;
        }
        o->buf = b, o->cap = cap;
    }
}

static void report_dir(char *out, size_t n) {
    const char *d = test_key("XCX_PERF_STEP_DIR");
    if (d && *d) {
        snprintf(out, n, "%s", d);
        return;
    }
    char logs[1024];
    if (sysinfo_log_folder(logs, sizeof logs)) snprintf(out, n, "%s/perf-runs", logs);
    else snprintf(out, n, "perf-runs");
}

// The earlier reports of the same setting (names sort by time): the PREV_MAX newest, newest first. Only those are read
// (on the render thread, after the run), so a folder of many long reports costs no more than a few.
#define PREV_MAX 8
typedef struct { const char *suffix, *self; char top[PREV_MAX][256]; int n; } Prev;

static int prev_cb(const char *name, int kind, uint64_t size, void *ctx) {
    (void)kind, (void)size;
    Prev *p = ctx;
    size_t ln = strlen(name), ls = strlen(p->suffix);
    if (strncmp(name, "perf-run-", 9) || ln < ls || ln >= sizeof p->top[0] || strcmp(name + ln - ls, p->suffix) ||
        strcmp(name, p->self) >= 0)
        return 0;
    int at = p->n;   // insert in order, newest first, keeping PREV_MAX
    while (at > 0 && strcmp(name, p->top[at - 1]) > 0) at--;
    if (at >= PREV_MAX) return 0;
    if (p->n < PREV_MAX) p->n++;
    memmove(p->top[at + 1], p->top[at], (size_t)(p->n - 1 - at) * sizeof p->top[0]);
    snprintf(p->top[at], sizeof p->top[0], "%s", name);
    return 0;
}

// Row idx of an earlier report's table ("<value> <secs> <fps> <frame ms> <p99 med> ..."; the values are the same, in
// the same order). 0 when it has no numbers (too short).
static int prev_row(const char *text, int idx, double *fps, double *avg, double *p99, double *gpu, double *replay) {
    const char *t = strstr(text, "\nvalue ");
    if (!t) return 0;
    t = strchr(t + 1, '\n');
    for (int i = 0; t && t[1] && t[1] != '\n'; i++, t = strchr(t + 1, '\n')) {
        if (i < idx) continue;
        char v[32];
        int secs;
        return sscanf(t + 1, "%31s %d %lf %lf %lf %*f %*d %lf %lf", v, &secs, fps, avg, p99, gpu, replay) == 7;
    }
    return 0;
}

static void write_report(const char *how) {
    char dir[1200], name[256], path[1500];
    report_dir(dir, sizeof dir);
    plat_file_mkdir_p(dir);
    const struct tm *t = &run.started;
    snprintf(name, sizeof name, "perf-run-%04d%02d%02d-%02d%02d%02d-%s.txt", t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
             t->tm_hour, t->tm_min, t->tm_sec, run.key);
    snprintf(path, sizeof path, "%s/%s", dir, name);
    Out o = {0};
    put(&o, "perf run %04d-%02d-%02d %02d:%02d:%02d, %s\n", t->tm_year + 1900, t->tm_mon + 1, t->tm_mday, t->tm_hour,
        t->tm_min, t->tm_sec, how);
    put(&o, "setting %s\nvalues %s\n", run.key, run.list);
    put(&o, "%.0f s per value, first %d s after each step and seconds slower than %.0f ms left out\n",
        run.secs, run.settle, STALL_MS);
    put(&o, "\nvalue        secs     fps  frame ms   p99 med  worst ms  hitch s    gpu ms replay ms cpu game %%    gpu %%   vram MB\n");
    Row rows[STEP_MAX];
    for (int i = 0; i < run.n; i++) {
        Row *r = &rows[i];
        row_of(i, r);
        if (!r->secs) {   // a step cut short by "perfstep stop", or only stalled seconds
            put(&o, "%-10s %6d   (too short: nothing left after the settle time)\n", run.values[i], 0);
            continue;
        }
        put(&o, "%-10s %6d %7.1f %9.2f %9.2f %9.1f %8d %9.2f %9.2f %10.0f %8.0f %9.0f\n", run.values[i], r->secs, r->fps,
            r->avg, r->p99, r->worst, r->hitch, r->gpu, r->replay, r->cpug, r->gpul, r->vram);
    }
    if (lines_dropped) put(&o, "(%d perflog lines past the run's reserved room left out)\n", lines_dropped);
    // the newest earlier report of the same setting and values
    // the newest of them run with the same values, seconds per value and settle time
    char suffix[96], want[sizeof run.list + 96], best[256] = "";
    snprintf(suffix, sizeof suffix, "-%s.txt", run.key);
    snprintf(want, sizeof want, "\nvalues %s\n%.0f s per value, first %d s after each step", run.list, run.secs,
             run.settle);
    Prev pv = {suffix, name, {{0}}, 0};
    plat_fs_list(dir, prev_cb, &pv);
    char *old = NULL;
    for (int i = 0; i < pv.n && !old; i++) {
        char ppath[1500];
        snprintf(ppath, sizeof ppath, "%s/%s", dir, pv.top[i]);
        uint64_t sz = 0;
        old = (char *)plat_file_read(ppath, &sz);
        if (old && !strstr(old, want)) free(old), old = NULL;
        else if (old) snprintf(best, sizeof best, "%s", pv.top[i]);
    }
    int compared = 0;
    if (old) {
        for (int i = 0; i < run.n; i++) {
            double fps, avg, p99, gpu, replay;
            if (!prev_row(old, i, &fps, &avg, &p99, &gpu, &replay) || !rows[i].secs) continue;
            if (!compared)
                put(&o, "\nagainst %s (same setting, values and times):\n"
                        "value      fps then    now  change   frame ms then    now  change   p99 then    now   gpu then    now  replay then    now\n",
                    best);
            put(&o, "%-10s %8.1f %6.1f %+7.1f %15.2f %6.2f %+7.2f %10.2f %6.2f %10.2f %6.2f %12.2f %6.2f\n", run.values[i], fps,
                rows[i].fps, rows[i].fps - fps, avg, rows[i].avg, rows[i].avg - avg, p99, rows[i].p99, gpu, rows[i].gpu,
                replay, rows[i].replay);
            compared = 1;
        }
        free(old);
    }
    if (!compared)
        put(&o, "\nno earlier report (of the newest %d) with the same setting, values and times to compare with\n",
            PREV_MAX);
    put(&o, "\nperflog lines of the run:\n");
    if (lines_n) put(&o, "%.*s", (int)lines_n, lines);
    int ok = o.buf && plat_file_write(path, o.buf, o.n);
    rt_log("perf step: report %s %s%s", ok ? "written to" : "could not be written to", path,
           ok && o.lost ? " (cut short: out of memory)" : "");
    // the table in the log too, so the run's result is there without the file
    if (o.buf) {
        char *table = strstr(o.buf, "\nvalue ");
        char *end = table ? strstr(table, "\nperflog lines") : NULL;
        if (table && end) {
            for (char *l = table + 1; l < end;) {
                char *e = memchr(l, '\n', (size_t)(end - l));
                if (!e) e = end;
                if (e > l) rt_log("perfrun: %.*s", (int)(e - l), l);
                l = e + 1;
            }
        }
    }
    free(o.buf);
}

static void finish(const char *how) {
    plat_mutex_lock(&lock);
    __atomic_store_n(&run.on, 0, __ATOMIC_RELEASE);
    plat_mutex_unlock(&lock);
    rt_log("perflog: run end %s %s", run.key, how);
    for (int i = 0; i < 2; i++) restore(&run.saved[i]);
    if (!cfg_save()) rt_log("perf step: could not write the settings file; the settings are back in memory only");
    write_report(how);
    if (quit_after) {
        rt_log("perf step: XCX_PERF_STEP_QUIT: the game quits now");
        test_hooks_request_quit();
    }
}

// XCX_PERF_STEP_SHOTS: asks boot.c for a picture of this present, which still shows the value now ending. The value
// goes into the file name with every character but letters, digits, '.', '-' and '_' made '_'.
static void shot_this_value(void) {
    char v[sizeof run.values[0]];
    snprintf(v, sizeof v, "%s", run.values[run.idx]);
    for (char *c = v; *c; c++)
        if (!isalnum((unsigned char)*c) && *c != '.' && *c != '-' && *c != '_') *c = '_';
    char dir[1200];
    report_dir(dir, sizeof dir);
    plat_file_mkdir_p(dir);
    const struct tm *t = &run.started;
    snprintf(shot_path, sizeof shot_path, "%s/perf-shot-%04d%02d%02d-%02d%02d%02d-%s-%d-%s.png", dir, t->tm_year + 1900,
             t->tm_mon + 1, t->tm_mday, t->tm_hour, t->tm_min, t->tm_sec, run.key, run.idx + 1, v);
    test_hooks_shot(shot_path);
}

// ---- hooks

// Every present, from test_hooks_frame (the game's render thread): the plan lines' requests, the autostart and the
// run's clock. Only this function starts, steps and ends a run, so those never race.
static void perf_step_frame(uint64_t frame) {
    (void)frame;
    uint64_t now = plat_now_ns();
    int a = __atomic_load_n(&asked, __ATOMIC_ACQUIRE);
    if ((a == 1 || a == 2) && __atomic_compare_exchange_n(&asked, &a, 3, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        if (a == 1 && !run.on) start(now);   // a refusal is logged
        else if (a == 1) rt_log("perf step: plan line: a run is already on (started by XCX_PERF_STEP_AUTOSTART)");
        else if (a == 2 && run.on) finish("stopped by the plan before the run's end");
        __atomic_store_n(&asked, 0, __ATOMIC_RELEASE);   // done: the plan line waiting for it goes on
        return;
    }
    if (!__atomic_load_n(&autostarted, __ATOMIC_ACQUIRE) && !run.on && autostart_s >= 0) {
        if (!world_at && test_world_loaded()) {
            world_at = now;
            rt_log("perf step: in the world; the run starts in %g s", autostart_s);
        }
        int zero = 0;   // claimed with a compare-and-swap: a plan's stop may have withdrawn it meanwhile
        if (world_at && (double)(now - world_at) >= autostart_s * 1e9 &&
            __atomic_compare_exchange_n(&autostarted, &zero, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            rt_log("perf step: XCX_PERF_STEP_AUTOSTART: %.1f s in the world, the run starts", (now - world_at) / 1e9);
            int ok = start(now);   // autostarted 2 covers the start for the plan lines, as busy does an end
            __atomic_store_n(&autostarted, 1, __ATOMIC_RELEASE);   // also when refused: no second try
            if (!ok && quit_after) {   // an unattended boot would otherwise run on until it is stopped
                rt_log("perf step: XCX_PERF_STEP_QUIT: the run did not start, the game quits now");
                test_hooks_request_quit();
            }
            return;
        }
    }
    if (run.on && now - run.step_at >= (uint64_t)(run.secs * 1e9)) {
        // The picture is of this present, which boot.c writes once the replay has drawn it (gfx_replay_async: after
        // this function returns). A setting changed now could reach that drawing (the brightness is applied when the
        // replay submits), so the next value comes one present later.
        if (shots && !shot_asked) {
            shot_this_value();
            shot_asked = 1;
            plat_mutex_lock(&lock);
            run.closing = 1;   // the save of the picture (boot.c, this present) is not measured
            plat_mutex_unlock(&lock);
            return;
        }
        shot_asked = 0;
        if (run.idx + 1 < run.n) {
            next_step(run.idx + 1, now);
        } else {
            __atomic_store_n(&busy, 1, __ATOMIC_RELEASE);   // run.on drops at once; the settings and report follow
            finish("complete");
            __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
        }
    }
}

// 1 while a run is on, a plan's request is not yet done, or XCX_PERF_STEP_AUTOSTART has not started its run.
static int run_pending(void) {
    // in this order: perf_step_frame sets busy before run.on drops and clears it after, and sets autostarted to 1 only
    // once start has returned, so no moment of a start or an end reads as nothing pending
    return (autostart_s >= 0 && __atomic_load_n(&autostarted, __ATOMIC_ACQUIRE) != 1) ||
           __atomic_load_n(&run.on, __ATOMIC_ACQUIRE) || __atomic_load_n(&busy, __ATOMIC_ACQUIRE) ||
           __atomic_load_n(&asked, __ATOMIC_ACQUIRE);
}

// Plan line "perfstep start|stop|wait [<s>]" (the overlay's thread). start and stop ask perf_step_frame, which acts
// at the next present, and hold the plan until it has finished acting (the run on, or refused; the run ended, its
// settings back and its report written), at most LINE_WAIT_S; one not taken by then is withdrawn. A stop while a start
// is asked withdraws the start; while a start is being acted on, it waits for it and then stops the run. wait holds the
// plan until no run is on, asked or still to autostart, at most <s> seconds (default: the longest run, RUN_MAX_S, plus a
// minute). A line still waiting at its limit is logged and the plan goes on.
static int perfstep_line(const char *args, uint64_t frame) {
    (void)frame;
    static uint64_t since;   // 0: the line starts now; else when it started (a held line runs again each frame)
    static double limit_s;
    static int stop_asked;   // stop: the stop is asked (0: waiting for a request in flight to finish first)
    uint64_t now = plat_now_ns();
    char verb[16] = "", arg[32] = "", more[2] = "";
    int k = sscanf(args, "%15s %31s %1s", verb, arg, more);
    int is_start = !strcmp(verb, "start"), is_stop = !strcmp(verb, "stop"), is_wait = !strcmp(verb, "wait");
    double secs = RUN_MAX_S + 60 + (autostart_s >= 0 ? autostart_s + 600 : 0);   // + the autostart and a load
    if (!since) {
        char *end = arg;
        if (is_wait && k == 2) secs = strtod(arg, &end);
        if (!(is_start || is_stop || is_wait) || k > 2 || (k == 2 && !is_wait) ||
            (k == 2 && (*end || !(secs >= 0 && secs <= RUN_MAX_S + 60 + 86400 + 600)))) {
            rt_log("perf step: plan line \"perfstep %s\": start, stop, or wait [<seconds, 0 to %d>]", args,
                   RUN_MAX_S + 60 + 86400 + 600);
            return 0;
        }
        int st = __atomic_load_n(&autostarted, __ATOMIC_ACQUIRE);   // first, as in run_pending
        int on = __atomic_load_n(&run.on, __ATOMIC_ACQUIRE);
        int b = __atomic_load_n(&busy, __ATOMIC_ACQUIRE), a = __atomic_load_n(&asked, __ATOMIC_ACQUIRE), zero = 0, one = 1;
        if (st == 2) b = 1;   // an autostart starting: wait for it as for busy
        if (is_start) {
            if (on || a || b || !__atomic_compare_exchange_n(&asked, &zero, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                rt_log("perf step: plan line: a run is already on or starting");
                return 0;
            }
            limit_s = LINE_WAIT_S;
        } else if (is_stop) {
            if (__atomic_compare_exchange_n(&asked, &one, 0, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                rt_log("perf step: plan line: the run asked for is withdrawn before it started");
                return 0;
            }
            zero = 0;
            if (!on && !a && !b && autostart_s >= 0 && !st) {
                if (__atomic_compare_exchange_n(&autostarted, &zero, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                    rt_log("perf step: plan line: the XCX_PERF_STEP_AUTOSTART run still to come is withdrawn");
                    return 0;
                }
                // the autostart was claimed since st was read: wait below, which reads run.on again
            } else if (!on && !a && !b) {   // st read first: no autostart in flight, so on is current
                rt_log("perf step: plan line: no run is on to stop");
                return 0;
            }
            stop_asked = 0;
            limit_s = LINE_WAIT_S;
        } else {
            if (!run_pending()) return 0;
            limit_s = secs;
        }
        since = now ? now : 1;
    }
    int st = __atomic_load_n(&autostarted, __ATOMIC_ACQUIRE);   // in run_pending's order
    int on = __atomic_load_n(&run.on, __ATOMIC_ACQUIRE);
    int b = __atomic_load_n(&busy, __ATOMIC_ACQUIRE) || st == 2, a = __atomic_load_n(&asked, __ATOMIC_ACQUIRE);
    if (is_start && !a) return since = 0, 0;   // done: the run on, or refused (logged)
    if (is_stop && !a && !b) {
        if (stop_asked || !on) return since = 0, 0;   // ended, or never began
        int zero = 0;   // what was in flight (a start being acted on) is done: now the stop
        if (__atomic_compare_exchange_n(&asked, &zero, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) stop_asked = 1;
    }
    if (is_wait && !run_pending()) return since = 0, 0;
    if ((double)(now - since) < limit_s * 1e9) return -1;
    int mine = is_start ? 1 : 2;   // a request perf_step_frame has not taken yet is withdrawn, so it never acts later
    if ((is_start || (is_stop && stop_asked)) &&
        __atomic_compare_exchange_n(&asked, &mine, 0, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        rt_log("perf step: plan line \"perfstep %s\": not taken within %.0f s; withdrawn, the plan goes on", args, limit_s);
    else
        rt_log("perf step: plan line \"perfstep %s\": still waiting after %.0f s; the plan goes on", args, limit_s);
    since = 0;
    return 0;
}

// Plan line "perf <label> [n]": the frame times of the last n frames (default 30: a plan's settle wait). The frame
// ring fills while the overlay is on (fps or full), the perf log is on, or a run is.
static int perf_line(const char *args, uint64_t frame) {
    (void)frame;
    char lbl[64] = "", num[16] = "", more[2] = "";
    int k = sscanf(args, "%63s %15s %1s", lbl, num, more), want = 30;
    if (k < 1) {
        rt_log("menu: test perf: perf <label> [frames, 1 to %d]", PERF_HISTORY);
        return 0;
    }
    if (k >= 2) {
        char *end;
        long v = strtol(num, &end, 10);
        if (k > 2 || *end || v < 1 || v > PERF_HISTORY) {
            rt_log("menu: test perf: \"%s\": perf <label> [frames, 1 to %d]", args, PERF_HISTORY);
            return 0;
        }
        want = (int)v;
    }
    PerfStats s;
    perfmon_snapshot(&s);
    float avg, p99, max;
    int n = rt_perf_step_frames(&s, want, &avg, &p99, &max);
    if (!n) rt_log("menu: test perf %s: none (no frame times: XCX_PERF_LOG=1 or the overlay on)", lbl);
    else rt_log("menu: test perf %s: %d frames avg %.2f p99 %.2f max %.2f ms gpu %.2f ms", lbl, n, avg, p99, max, s.gpu_ms);
    return 0;
}

// The newest want frame times of s (1 to PERF_HISTORY): their average, 99th percentile (the value 99% of the way
// up the sorted times) and worst; any output may be NULL. Returns how many there were (0: none, the outputs 0).
int rt_perf_step_frames(const PerfStats *s, int want, float *avg, float *p99, float *max) {
    if (want < 1) want = 1;
    if (want > PERF_HISTORY) want = PERF_HISTORY;
    float f[PERF_HISTORY], sum = 0;
    int n = 0;
    for (int i = PERF_HISTORY - 1; i >= 0 && n < want; i--)   // oldest first: the newest are at the end
        if (s->frame_ms[i] > 0) sum += f[n++] = s->frame_ms[i];
    if (n) qsort(f, (size_t)n, sizeof *f, cmp_float);
    if (avg) *avg = n ? sum / n : 0;
    if (p99) *p99 = n ? f[(int)((n - 1) * 0.99f)] : 0;
    if (max) *max = n ? f[n - 1] : 0;
    return n;
}

// boot.c, behind TEST_HOOKS_ON().
void test_perf_init(void) {
    const char *as = test_key("XCX_PERF_STEP_AUTOSTART");
    if (as && *as) {
        char *end;
        double v = strtod(as, &end);
        if (end != as && !*end && v >= 0 && v <= 86400) autostart_s = v;
        else rt_log("perf step: XCX_PERF_STEP_AUTOSTART=%s is not a number of seconds from 0 to 86400: ignored", as);
    }
    quit_after = test_key_set("XCX_PERF_STEP_QUIT");
    shots = test_key_set("XCX_PERF_STEP_SHOTS");
    test_hooks_on_frame(perf_step_frame);
    test_plan_op("perfstep", perfstep_line);
    test_plan_op("perf", perf_line);
}

// Each perflog line (menu.cpp perf_log_tick), with its numbers: kept while a run is on.
void rt_perf_step_sample(const char *line, const PerfStats *s, float p99) {
    plat_mutex_lock(&lock);
    if (run.on) {
        size_t l = strlen(line);
        if (lines_n + l + 1 <= lines_cap) {   // reserved at start for the whole run (start); never grows here
            memcpy(lines + lines_n, line, l);
            lines_n += l;
            lines[lines_n++] = '\n';
        } else {
            lines_dropped++;
        }
        // a perflog line sums up the second before it: it counts once that whole second is past the settle time
        uint64_t now = plat_now_ns();
        int settled = now - run.step_at >= (uint64_t)(run.settle + 1) * 1000000000ull;
        if (settled && !run.closing && s->frame_ms_max <= STALL_MS && s->fps > 0 && n_samples < SAMPLE_MAX)
            samples[n_samples++] = (Sample){s->fps, s->frame_ms_avg, p99, s->frame_ms_max, s->gpu_ms, s->replay_ms,
                                            s->cpu_game_pct, s->gpu_pct, s->vram_used_mb, run.idx};
    }
    plat_mutex_unlock(&lock);
}

// The stepped setting ("XCX_..."), for the perflog tag; NULL with no run on. The text can change only when the next
// run starts (load_list); a reader that kept the pointer across that sees the new setting's name, which is the tag the
// next perflog line should carry anyway.
const char *rt_perf_step_setting(void) { return __atomic_load_n(&run.on, __ATOMIC_ACQUIRE) ? run.setting : NULL; }

// The box text (menu.cpp perf_step_draw); 0 with no run on. out may be NULL to ask only whether a run is on.
int rt_perf_step_status(char *out, size_t n) {
    if (!__atomic_load_n(&run.on, __ATOMIC_ACQUIRE)) return 0;
    if (!out) return 1;
    plat_mutex_lock(&lock);   // the present thread starts, steps and ends the run under it
    if (!run.on) {
        plat_mutex_unlock(&lock);
        return 0;
    }
    double left = run.secs - ((double)plat_now_ns() - (double)run.step_at) / 1e9;
    snprintf(out, n, "Perf run: %s = %s   (value %d of %d, next in %.0f s)", run.key, run.values[run.idx], run.idx + 1,
             run.n, left > 0 ? left : 0);
    plat_mutex_unlock(&lock);
    return 1;
}
