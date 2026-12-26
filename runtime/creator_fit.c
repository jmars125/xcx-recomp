// The player's own fit values, <profile>/creator-fit.txt (creator_fit.h; docs/character-creator.md).
//
// The first line is FIT_HEAD, then one line "hair <base face> <ResourceID> <size> <x> <y> <z> <tilt>" per changed
// hairstyle, all whole numbers, the line changed the longest time ago first. A line that is not one of ours or is outside
// the limits is dropped at the next write. A file this build can't read whole (another first line, more lines than FIT_MAX,
// a read error) is left as it is: nothing is written to it for the rest of the run, and changes last until the game exits.
#include "creator_fit.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "romfs_mods.h"
#include "platform/platform.h"

#define FIT_NAME "creator-fit.txt"
#define FIT_HEAD "xcx-creator-fit 1"
#define FIT_MAX 512
#define FIT_IDLE 60   // ticks (60 Hz) without a change before the file is written
#define FIT_LINE 64   // a line of ours is shorter

typedef struct { uint16_t face, item; CreatorFit v; } FitLine;
static const CreatorFit unchanged = {100, 0, 0, 0, 0};
// Everything here but the atomics is read and changed under fit_file_lock; no other lock is taken while it is held.
static PlatMutex fit_file_lock = PLAT_MUTEX_INIT;
static FitLine lines[FIT_MAX];
static int n_lines;
static enum { FIT_UNREAD, FIT_READ, FIT_REFUSED } state;
static uint32_t changes;      // atomic
static int dirty;             // atomic: the table has changes the file does not have
static uint64_t changed_at;   // atomic: frame_step_ticks() of the last change

static int fit_path(char *out, size_t cap) {
    const char *dir = rt_config()->profile;
    return dir && snprintf(out, cap, "%s/" FIT_NAME, dir) < (int)cap;
}

static int within(int v, int max) { return v >= -max && v <= max; }

static int line_ok(long long face, long long item, const int v[5]) {
    return face >= 0 && face < CREATOR_FIT_FACES && item > 0 && item <= UINT16_MAX && v[0] >= CREATOR_FIT_SIZE_MIN &&
           v[0] <= CREATOR_FIT_SIZE_MAX && within(v[1], CREATOR_FIT_SHIFT_MAX) && within(v[2], CREATOR_FIT_SHIFT_MAX) &&
           within(v[3], CREATOR_FIT_SHIFT_MAX) && within(v[4], CREATOR_FIT_TILT_MAX);
}

static int find(uint32_t face, uint32_t item) {
    for (int i = 0; i < n_lines; i++)
        if (lines[i].face == face && lines[i].item == item) return i;
    return -1;
}

static void drop(int i) {
    memmove(lines + i, lines + i + 1, sizeof lines[0] * (size_t)(n_lines - 1 - i));
    n_lines--;
}

static void refuse(const char *path, const char *why) {
    state = FIT_REFUSED;
    n_lines = 0;
    rt_log("creator fit: %s %s: it is left as it is, and changes last for this run only", path, why);
}

static int parse(const char *s, FitLine *l) {
    int face, item, v[5], end = 0;
    // a field is at most 6 characters, so no number overflows an int; a longer one leaves digits behind and fails
    if (sscanf(s, "hair %6d %6d %6d %6d %6d %6d %6d%n", &face, &item, &v[0], &v[1], &v[2], &v[3], &v[4], &end) != 7) return 0;
    if (s[end + (int)strspn(s + end, " \t\r\n")] || !line_ok(face, item, v)) return 0;
    *l = (FitLine){(uint16_t)face, (uint16_t)item, {(int16_t)v[0], (int16_t)v[1], (int16_t)v[2], (int16_t)v[3], (int16_t)v[4]}};
    return 1;
}

static void load(void) {
    if (state != FIT_UNREAD) return;
    state = FIT_READ;
    char path[ROMFS_MOD_PATH_CAP], s[FIT_LINE] = "";
    if (!fit_path(path, sizeof path)) return;
    FILE *f = fopen(path, "r");
    if (!f) {
        if (errno != ENOENT) refuse(path, "cannot be read");
        return;
    }
    int empty = !fgets(s, sizeof s, f);   // nothing in it to lose: written like a new one
    s[strcspn(s, "\r\n")] = 0;
    const char *why = !empty && strcmp(s, FIT_HEAD) ? "does not start with \"" FIT_HEAD "\"" : NULL;
    int skipped = 0;
    while (!why && fgets(s, sizeof s, f)) {
        size_t n = strlen(s);
        FitLine l;
        if (n && s[n - 1] != '\n' && !feof(f)) {   // longer than a line of ours
            for (int ch; (ch = fgetc(f)) != EOF && ch != '\n';) {}
            skipped++;
        } else if (!parse(s, &l)) {
            skipped += s[strspn(s, " \t\r\n")] != 0;   // blank lines are not counted
        } else {
            int at = find(l.face, l.item);   // written twice: the later line counts
            if (at >= 0) drop(at);
            if (n_lines == FIT_MAX) why = "has more lines than this build keeps";
            else if (memcmp(&l.v, &unchanged, sizeof unchanged)) lines[n_lines++] = l;
        }
    }
    if (ferror(f)) why = "cannot be read";
    fclose(f);
    if (why) {
        refuse(path, why);
        return;
    }
    if (n_lines) __atomic_fetch_add(&changes, 1, __ATOMIC_RELEASE);
    rt_log("creator fit: %d lines read from %s%s", n_lines, path, skipped ? " (some lines were not ours and are dropped at the next write)" : "");
}

int creator_fit_get(uint32_t face, uint32_t item, CreatorFit *out) {
    plat_mutex_lock(&fit_file_lock);
    load();
    int i = find(face, item);
    *out = i >= 0 ? lines[i].v : unchanged;
    plat_mutex_unlock(&fit_file_lock);
    return i >= 0;
}

int creator_fit_put(uint32_t face, uint32_t item, CreatorFit v) {
    const int n[5] = {v.size, v.x, v.y, v.z, v.tilt};
    if (!line_ok(face, item, n)) return 0;
    plat_mutex_lock(&fit_file_lock);
    load();
    int i = find(face, item), keep = memcmp(&v, &unchanged, sizeof v) != 0;
    if (i >= 0 ? memcmp(&lines[i].v, &v, sizeof v) != 0 : keep) {
        if (i >= 0) {
            drop(i);
        } else if (n_lines == FIT_MAX) {
            rt_log("creator fit: %s has %d lines: hairstyle %u on face %u, changed the longest time ago, is dropped", FIT_NAME, FIT_MAX, lines[0].item, lines[0].face);
            drop(0);
        }
        if (keep) lines[n_lines++] = (FitLine){(uint16_t)face, (uint16_t)item, v};
        __atomic_store_n(&changed_at, frame_step_ticks(), __ATOMIC_RELAXED);
        __atomic_store_n(&dirty, 1, __ATOMIC_RELEASE);
        __atomic_fetch_add(&changes, 1, __ATOMIC_RELEASE);
    }
    plat_mutex_unlock(&fit_file_lock);
    return 1;
}

uint32_t creator_fit_changes(void) { return __atomic_load_n(&changes, __ATOMIC_ACQUIRE); }

void creator_fit_flush(void) {
    if (!__atomic_load_n(&dirty, __ATOMIC_ACQUIRE)) return;
    plat_mutex_lock(&fit_file_lock);
    char path[ROMFS_MOD_PATH_CAP];
    if (__atomic_exchange_n(&dirty, 0, __ATOMIC_ACQ_REL) && state == FIT_READ && fit_path(path, sizeof path)) {
        static char buf[sizeof FIT_HEAD + FIT_MAX * FIT_LINE];
        int n = snprintf(buf, sizeof buf, FIT_HEAD "\n");
        for (int i = 0; i < n_lines; i++)
            n += snprintf(buf + n, sizeof buf - (size_t)n, "hair %u %u %d %d %d %d %d\n", lines[i].face, lines[i].item, lines[i].v.size,
                          lines[i].v.x, lines[i].v.y, lines[i].v.z, lines[i].v.tilt);
        if (!plat_file_write_atomic(path, buf, (size_t)n)) rt_log("creator fit: cannot write %s", path);
    }
    plat_mutex_unlock(&fit_file_lock);
}

void creator_fit_present(void) {
    if (__atomic_load_n(&dirty, __ATOMIC_ACQUIRE) && frame_step_ticks() - __atomic_load_n(&changed_at, __ATOMIC_RELAXED) >= FIT_IDLE)
        creator_fit_flush();
}
