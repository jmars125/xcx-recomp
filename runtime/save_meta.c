// Save metadata (test hook): what the loaded save holds, read from the running game (XCX_SAVE_META=1), so a test can
// check the game state a grant or a plan left and a save can be described without opening its files. A test key
// (runtime/cfg_rows/test_game_state.inc, docs/testing.md): environment only. XCX DE 2.0.0 only (the object's address).
//
// The save files are encrypted on disk, but the game keeps its game data in memory in plain form: the object whose
// pointer is at main + 0x1DC1408 (runtime/flag_store.h GAME_DATA; null until a save is loaded), the one the built-in
// Max Funds cheat writes (cheats.c, its funds entry) and the flag store lives in (+0x72E78). This writes that object
// out with a small JSON beside it: the fields below, read from the dump, so a test reads numbers rather than bytes.
//
//   XCX_SAVE_META=1                on
//   XCX_SAVE_META_DIR=<folder>     where the dumps go (default <profile>/save-meta; tools/run_game.py deletes its copy
//                                  of the profile after the run, so give a run a folder of its own)
//   XCX_SAVE_META_SETTLE=<s>       seconds after the party leader is first in the field, after a save loaded from the
//                                  title, before the "world" dump, 0 to 600 (default 10): the loaded save before play
//                                  changes it. A save loaded later from the game's menu gets no world dump (a plan's
//                                  meta line takes one)
//   XCX_SAVE_META_EVERY=<s>        also a dump every that many seconds in the world (0 to 3600; default 0, none)
//   XCX_SAVE_META_BYTES=<n>        bytes of the object to write, 4096 to 16777216 (default 720896, flag_store.h
//                                  GAME_DATA_SIZE; a dump stops early at an unreadable page)
//   XCX_SAVE_META_FIELDS=<name:off:type ...>   more JSON fields (spaces, commas or semicolons between them, up to 2047
//                                  characters, FIELD_MAX fields in all): off is hex from the object, up to 0x1000000;
//                                  type u8 u16 u32 s32 f32 f32x3 dt8 (a packed local date) or str<N> (N up to 256); a
//                                  name that is already there is replaced
// Plan line `meta <label>` writes a dump at that point of the plan.
//
// Each dump is gamedata-<reason>-<time>-<n>.bin and meta-<reason>-<time>-<n>.json (n counts the run's dumps), the JSON
// again as latest-<reason>.json and latest.json. Reasons: "world", "commit" (at the next present after the game
// finished writing a save, fs_host.c save_commit_locked), "every", and a plan line's label. The object is copied in
// that frame on the guest render thread while the game thread runs on, so a field the game writes meanwhile may be
// newer than the save, or (a multi-byte field written at that moment) torn; a commit dump is the save's state as of
// the next present, not a byte copy of the file. Tests read stable fields (money, flags, counts), where that holds.
// The copies are written in order by one writer thread, so latest.json is the newest; with QUEUE dumps waiting, a
// new one is left out (logged). The run's end (boot.c rt_frame_presented) waits for them (save_meta_flush).
//
// Nothing here writes game memory. A dump holds the player's own game data, as the save does.
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "dev_warp.h"
#include "flag_store.h"
#include "host.h"
#include "platform/platform.h"
#include "test_hooks.h"

#define FIELD_MAX 48
#define QUEUE 4
#define FLUSH_MS 10000   // the run's end waits this long at most for the dumps still being written
#define NS 1000000000ull

enum { T_U8, T_U16, T_U32, T_S32, T_F32, T_F32X3, T_DT8, T_STR };
typedef struct { char name[32]; uint32_t off; int type, size; } Field;

static int on, settle = 10, every;
static uint64_t want_bytes = GAME_DATA_SIZE;
static Field fields[FIELD_MAX];
static int nfields;
static char dir[1024];
static uint64_t world_at;               // when the leader was first in the field after a load from the title (atomic:
                                        // a plan line's dump reads it too); 0 while waiting
static uint64_t last_every;             // guest render thread (the frame function) only
static int world_done, was_in_world;
static volatile int32_t commit_flag;
static uint32_t dumps;                  // the run's dump count (atomic), in the file names

static int type_of(const char *t, int *size) {
    static const struct { const char *name; int type, size; } fixed[] = {
        {"u8", T_U8, 1}, {"u16", T_U16, 2}, {"u32", T_U32, 4}, {"s32", T_S32, 4},
        {"f32", T_F32, 4}, {"f32x3", T_F32X3, 12}, {"dt8", T_DT8, 8},
    };
    for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++)
        if (!strcmp(t, fixed[i].name)) return *size = fixed[i].size, fixed[i].type;
    if (!strncmp(t, "str", 3) && t[3] >= '1' && t[3] <= '9') {
        char *end;
        long n = strtol(t + 3, &end, 10);
        if (!*end && n <= 256) return *size = (int)n, T_STR;
    }
    return -1;
}

static void add_field(const char *spec) {
    Field f = {0};
    char off[16] = "", type[16] = "", *end;
    if (sscanf(spec, "%31[^:]:%15[^:]:%15s", f.name, off, type) != 3 || (f.type = type_of(type, &f.size)) < 0) {
        rt_log("save meta: field \"%s\" is not name:offset:type, left out", spec);
        return;
    }
    unsigned long long o = strtoull(off, &end, 16);
    if (off[0] == '-' || off[0] == '+' || end == off || *end || o > 0x1000000u) {
        rt_log("save meta: field \"%s\": the offset is not a hex number up to 1000000, left out", spec);
        return;
    }
    f.off = (uint32_t)o;
    for (int i = 0; i < nfields; i++)
        if (!strcmp(fields[i].name, f.name)) {
            fields[i] = f;
            return;
        }
    if (nfields == FIELD_MAX) {
        rt_log("save meta: more than %d fields, \"%s\" left out", FIELD_MAX, spec);
        return;
    }
    fields[nfields++] = f;
}

// A test key as a whole number in lo..hi; def when unset, def with a log line when it is not one.
static long key_int(const char *name, long lo, long hi, long def) {
    const char *v = test_key(name);
    if (!v || !*v) return def;
    char *end;
    long n = strtol(v, &end, 10);
    if (end == v || *end || n < lo || n > hi) {
        rt_log("save meta: %s=%s is not a number from %ld to %ld; %ld used", name, v, lo, hi, def);
        return def;
    }
    return n;
}

void save_meta_committed(void) {
    if (on) plat_xchg32(&commit_flag, 1);
}

// One JSON: a few hundred bytes plus the fields; FIELD_MAX str256 fields of escaped bytes stay under 90 KB.
typedef struct { char s[128 << 10]; size_t n; int cut; } Buf;

static void put(Buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(Buf *b, const char *fmt, ...) {
    if (b->cut) return;
    va_list ap;
    va_start(ap, fmt);
    int k = vsnprintf(b->s + b->n, sizeof b->s - b->n, fmt, ap);
    va_end(ap);
    if (k < 0 || b->n + (size_t)k >= sizeof b->s) b->cut = 1, b->s[b->n] = 0;
    else b->n += (size_t)k;
}

static void json_str(Buf *f, const char *s) {
    put(f, "\"");
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') put(f, "\\%c", c);
        else if (c < 0x20 || c >= 0x7F) put(f, "\\u%04x", c);   // a name in another script: its bytes, escaped
        else put(f, "%c", c);
    }
    put(f, "\"");
}

static void put_float(Buf *f, float v) {   // JSON has no NaN or infinity: a wrong offset shows as null
    if (isfinite(v)) put(f, "%.3f", v);
    else put(f, "null");
}

static void field_json(Buf *f, const Field *fd, const uint8_t *obj, uint64_t have) {
    if ((uint64_t)fd->off + (uint64_t)fd->size > have) {
        put(f, "null");
        return;
    }
    const uint8_t *p = obj + fd->off;
    uint16_t u16;
    uint32_t u32;
    int32_t s32;
    float v[3];
    char s[257];
    switch (fd->type) {
    case T_U8: put(f, "%u", p[0]); break;
    case T_U16: memcpy(&u16, p, 2), put(f, "%u", u16); break;
    case T_U32: memcpy(&u32, p, 4), put(f, "%u", u32); break;
    case T_S32: memcpy(&s32, p, 4), put(f, "%d", s32); break;
    case T_F32: memcpy(v, p, 4), put_float(f, v[0]); break;
    case T_DT8:   // u16 year, u8 month, day, hour, minute, second
        memcpy(&u16, p, 2);
        put(f, "\"%04u-%02u-%02u %02u:%02u:%02u\"", u16, p[2], p[3], p[4], p[5], p[6]);
        break;
    case T_F32X3:
        memcpy(v, p, 12);
        put(f, "[");
        for (int i = 0; i < 3; i++) {
            if (i) put(f, ", ");
            put_float(f, v[i]);
        }
        put(f, "]");
        break;
    default:
        memcpy(s, p, (size_t)fd->size);
        s[fd->size] = 0;
        json_str(f, s);
    }
}

// ---- the writer thread: dumps are copied in the frame that asks and written here, in order
typedef struct { uint8_t *obj; uint64_t have; Buf *json; char reason[40], stamp[48]; } Dump;

static PlatMutex q_lock = PLAT_MUTEX_INIT;
static PlatCond q_cond = PLAT_COND_INIT;
static Dump *queue[QUEUE];
static int q_head, q_len, writing;   // q_lock

static void free_dump(Dump *d) {
    free(d->obj);
    free(d->json);
    free(d);
}

static void writer(void *arg) {
    (void)arg;
    for (;;) {
        plat_mutex_lock(&q_lock);
        while (!q_len) plat_cond_wait(&q_cond, &q_lock);
        Dump *d = queue[q_head];
        q_head = (q_head + 1) % QUEUE, q_len--, writing = 1;
        plat_mutex_unlock(&q_lock);
        char path[1200];
        snprintf(path, sizeof path, "%s/gamedata-%s-%s.bin", dir, d->reason, d->stamp);
        int ok = plat_file_write(path, d->obj, (size_t)d->have);
        snprintf(path, sizeof path, "%s/meta-%s-%s.json", dir, d->reason, d->stamp);
        ok &= plat_file_write(path, d->json->s, d->json->n);
        snprintf(path, sizeof path, "%s/latest-%s.json", dir, d->reason);
        ok &= plat_file_write_atomic(path, d->json->s, d->json->n);
        snprintf(path, sizeof path, "%s/latest.json", dir);
        ok &= plat_file_write_atomic(path, d->json->s, d->json->n);
        rt_log("save meta: %s: %llu bytes of the game data object%s to %s", d->reason, (unsigned long long)d->have,
               ok ? "" : " (NOT all written)", dir);
        free_dump(d);
        plat_mutex_lock(&q_lock);
        writing = 0;
        plat_mutex_unlock(&q_lock);
    }
}

void save_meta_flush(void) {
    if (!on) return;
    for (uint64_t end = plat_now_ms() + FLUSH_MS;; plat_sleep_ms(10)) {
        plat_mutex_lock(&q_lock);
        int busy = q_len || writing;
        plat_mutex_unlock(&q_lock);
        if (!busy) return;
        if (plat_now_ms() >= end) {
            rt_log("save meta: the dumps are still being written after %d s; the run ends without them", FLUSH_MS / 1000);
            return;
        }
    }
}

// 1 when the dump was taken (and queued, or left out with a log line); 0 with no game data object yet.
static int dump(const char *reason) {
    const RtLoaded *m = ldr_module(0);
    uint64_t ptr = 0;
    if (!m || !plat_mem_read(m->base + GAME_DATA, &ptr, sizeof ptr) || !ptr || ptr >= RT_ADDRESS_LIMIT) return 0;
    Dump *d = calloc(1, sizeof *d);
    uint8_t *obj = malloc(want_bytes);
    Buf *f = calloc(1, sizeof *f);
    if (!d || !obj || !f) {
        free(d);
        free(obj);
        free(f);
        rt_log("save meta: %s: out of memory, no dump", reason);
        return 1;
    }
    d->obj = obj, d->json = f;
    uint64_t have = want_bytes;
    if (!plat_mem_read(ptr, obj, want_bytes)) {   // past the object's readable end: page by page
        have = 0;
        while (have < want_bytes) {
            uint64_t n = 0x1000 - ((ptr + have) & 0xFFF);
            if (n > want_bytes - have) n = want_bytes - have;
            if (!plat_mem_read(ptr + have, obj + have, n)) break;
            have += n;
        }
    }
    d->have = have;
    struct tm lt;
    char when[40], ymd[24];
    plat_local_time(&lt);
    strftime(ymd, sizeof ymd, "%Y%m%d-%H%M%S", &lt);
    strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", &lt);
    snprintf(d->stamp, sizeof d->stamp, "%s-%03u", ymd, __atomic_add_fetch(&dumps, 1, __ATOMIC_RELAXED));
    snprintf(d->reason, sizeof d->reason, "%s", reason);
    uint64_t since = __atomic_load_n(&world_at, __ATOMIC_RELAXED);
    float pos[3];
    int live = dev_warp_player_pos(pos);
    put(f, "{\n  \"reason\": ");
    json_str(f, reason);
    put(f, ",\n  \"time\": \"%s\",\n", when);
    put(f, "  \"field_seconds\": %.1f,\n", since ? (plat_now_ns() - since) / 1e9 : -1.0);   // since the world dump's clock
    put(f, "  \"bytes\": %llu,\n  \"dump\": \"gamedata-%s-%s.bin\"", (unsigned long long)have, d->reason, d->stamp);
    put(f, ",\n  \"zone\": %u,\n  \"leader\": ", dev_warp_zone());   // where the party is now, not the saved place
    if (live) {
        put(f, "[");
        for (int i = 0; i < 3; i++) {
            if (i) put(f, ", ");
            put_float(f, pos[i]);
        }
        put(f, "]");
    } else {
        put(f, "null");
    }
    put(f, ",\n  \"fields\": {");
    for (int i = 0; i < nfields; i++) {
        put(f, "%s\n    ", i ? "," : "");
        json_str(f, fields[i].name);
        put(f, ": ");
        field_json(f, &fields[i], obj, have);
    }
    put(f, "\n  }\n}\n");
    if (f->cut) {
        rt_log("save meta: %s: the JSON is over %u KB; its fields left out (fewer or shorter fields)", reason,
               (unsigned)(sizeof f->s >> 10));
        f->n = 0, f->cut = 0;
        put(f, "{\n  \"reason\": ");
        json_str(f, reason);
        put(f, ",\n  \"error\": \"the fields are over %u KB\"\n}\n", (unsigned)(sizeof f->s >> 10));
    }
    plat_mutex_lock(&q_lock);
    int queued = q_len < QUEUE;
    if (queued) queue[(q_head + q_len++) % QUEUE] = d, plat_cond_signal(&q_cond);
    plat_mutex_unlock(&q_lock);
    if (!queued) {
        rt_log("save meta: %s: %d dumps are still being written, this one left out", reason, QUEUE);
        free_dump(d);
    }
    return 1;
}

// Every presented frame (test_hooks_frame, guest render thread).
static void meta_frame(uint64_t frame) {
    (void)frame;
    int in = test_world_loaded();
    uint64_t now = plat_now_ns();
    if (in && !was_in_world) {   // a save loading from the title: the world dump's clock waits for the field
        __atomic_store_n(&world_at, 0, __ATOMIC_RELAXED);
        world_done = 0, last_every = now;
    }
    was_in_world = in;
    if (plat_xchg32(&commit_flag, 0) && !dump("commit")) rt_log("save meta: commit: no game data object");
    if (!in) return;
    if (!world_done) {
        float p[3];
        uint64_t at = __atomic_load_n(&world_at, __ATOMIC_RELAXED);
        if (!at && dev_warp_player_pos(p)) __atomic_store_n(&world_at, at = now, __ATOMIC_RELAXED);
        if (at && now - at >= (uint64_t)settle * NS) world_done = dump("world");   // again next frame without an object
    }
    if (every > 0 && now - last_every >= (uint64_t)every * NS) {
        last_every = now;
        if (!dump("every")) rt_log("save meta: every: no game data object");
    }
}

// Plan line "meta <label>": a dump now, named after the label (letters, digits, - and _, up to 32).
static int line_meta(const char *args, uint64_t frame) {
    (void)frame;
    while (*args == ' ' || *args == '\t') args++;
    size_t n = strspn(args, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_");
    if (!n || n > 32 || args[n + strspn(args + n, " \t\r")]) {
        rt_log("menu: test meta: needs a label of letters, digits, - and _ (up to 32)");
        return 0;
    }
    char label[40];
    snprintf(label, sizeof label, "%.*s", (int)n, args);
    if (!on) rt_log("menu: test meta %s: the save metadata is off (XCX_SAVE_META not set, or not the 2.0.0 game)", label);
    else if (!dump(label)) rt_log("menu: test meta %s: no game data object (no save loaded)", label);
    return 0;
}

void test_save_meta_init(void) {
    test_plan_op("meta", line_meta);
    if (!test_key_set("XCX_SAVE_META")) return;
    if (!dev_warp_available()) {   // the object's address is the 2.0.0 game's (dev_warp.c knows the build)
        rt_log("save meta: XCX_SAVE_META needs the 2.0.0 game, ignored");
        return;
    }
    settle = (int)key_int("XCX_SAVE_META_SETTLE", 0, 600, 10);
    every = (int)key_int("XCX_SAVE_META_EVERY", 0, 3600, 0);
    want_bytes = (uint64_t)key_int("XCX_SAVE_META_BYTES", 4096, 16 << 20, GAME_DATA_SIZE);
    const char *d = test_key("XCX_SAVE_META_DIR");
    int n = d && *d ? snprintf(dir, sizeof dir, "%s", d)
                    : snprintf(dir, sizeof dir, "%s/save-meta", rt_config()->profile);
    if (n < 0 || n >= (int)sizeof dir) {
        rt_log("save meta: the folder's path is over %d characters (XCX_SAVE_META_DIR); off", (int)sizeof dir - 1);
        return;
    }
    plat_file_mkdir_p(dir);
    // Found by comparing saves of one game: two places 45 minutes apart, and saves around Division changes.
    add_field("funds:1B5CC:u32");
    add_field("miranium:1B5D0:u32");
    add_field("division:79ACC:u8");       // 1..8: Pathfinders, Interceptors, Harriers, Reclaimers, Curators,
                                          // Prospectors, Outfitters, Mediators
    add_field("position:95560:f32x3");    // where the save was made (party leader), not where the party is now
    add_field("saved_unix:95688:u32");    // the save's time, Unix seconds
    add_field("saved_local:95698:dt8");   // the same as local date and time: u16 year, u8 month, u8 day, u8 h, m, s
    const char *list = test_key("XCX_SAVE_META_FIELDS");
    if (list && *list) {
        char buf[2048], *save = NULL;
        if (strlen(list) >= sizeof buf)
            rt_log("save meta: XCX_SAVE_META_FIELDS is over %d characters; cut", (int)sizeof buf - 1);
        snprintf(buf, sizeof buf, "%s", list);
        for (char *t = strtok_r(buf, " ,;", &save); t; t = strtok_r(NULL, " ,;", &save)) add_field(t);
    }
    if (!plat_thread_spawn(writer, NULL, "save_meta", 0)) {
        rt_log("save meta: no writer thread; off");
        return;
    }
    on = 1;
    test_hooks_on_frame(meta_frame);
    rt_log("save meta: on, %d fields, to %s; the world dump %d s after the field is up%s", nfields, dir, settle,
           every > 0 ? ", and every few seconds" : "");
}
