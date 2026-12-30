// The player's own fit values, <profile>/creator-fit.txt (creator_fit.h; docs/character-creator.md).
//
// The first line is FIT_HEAD, then one line per changed style, the one changed the longest time ago first:
//   hair <base face> <ResourceID> <size> <x> <y> <z> <tilt>
//   mustache <base face> <style> <size> <x> <y> <z> <tilt> <styles>     and the same with "beard"
// all whole numbers but <styles>, the 16 hex digits of the head mod's style list the values were made with. A version 1 file
// (FIT_HEAD_1) has only hair lines and is written as version 2. A line that is not one of ours or is outside the limits is
// dropped at the next write. A file this build can't read whole (another first line, more lines than FIT_MAX, a read error)
// is left as it is: nothing is written to it for the rest of the run, and changes last until the game exits.
#include "creator_fit.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "avatar_beard.h"
#include "host.h"
#include "romfs_mods.h"
#include "platform/platform.h"

#define FIT_NAME "creator-fit.txt"
#define FIT_HEAD "xcx-creator-fit 2"
#define FIT_HEAD_1 "xcx-creator-fit 1"
#define FIT_MAX 512
#define FIT_IDLE 60   // ticks (60 Hz) without a change before the file is written
#define FIT_LINE 80   // a line of ours is shorter
#define MALE_FACES 7  // base faces 0 to 6: the others have no facial hair

enum { KIND_HAIR, KIND_MUSTACHE, KIND_BEARD, KINDS };
static const char *const kind_name[KINDS] = {"hair", "mustache", "beard"};
typedef struct { uint16_t kind, face, item; uint64_t styles; } FitKey;   // styles: 0 for a hairstyle
typedef struct { FitKey k; CreatorFit v; } FitLine;
static const CreatorFit unchanged = {100, 0, 0, 0, 0};
// Everything here but the atomics is read and changed under fit_file_lock; no other lock is taken while it is held.
static PlatMutex fit_file_lock = PLAT_MUTEX_INIT;
static FitLine lines[FIT_MAX];
static int n_lines;
static enum { FIT_UNREAD, FIT_READ, FIT_REFUSED } state;
static uint32_t changes;      // atomic
static int n_hair = -1;       // atomic: how many lines are a hairstyle's, for creator_fit_any; -1 before the file was read
static int dirty;             // atomic: the table has changes the file does not have
static uint64_t changed_at;   // atomic: frame_step_ticks() of the last change

static int fit_path(char *out, size_t cap) {
    const char *dir = rt_config()->profile;
    return dir && snprintf(out, cap, "%s/" FIT_NAME, dir) < (int)cap;
}

static int within(int v, int max) { return v >= -max && v <= max; }

static int key_ok(int kind, long long face, long long item) {
    if (kind == KIND_HAIR) return face >= 0 && face < CREATOR_FIT_FACES && item > 0 && item <= UINT16_MAX;
    return face >= 0 && face < MALE_FACES && item > 0 && item <= (kind == KIND_BEARD ? AVATAR_BEARD_MAX_BEARDS : AVATAR_BEARD_MAX_MUSTACHES);
}

static int values_ok(const int v[5]) {
    return v[0] >= CREATOR_FIT_SIZE_MIN && v[0] <= CREATOR_FIT_SIZE_MAX && within(v[1], CREATOR_FIT_SHIFT_MAX) &&
           within(v[2], CREATOR_FIT_SHIFT_MAX) && within(v[3], CREATOR_FIT_SHIFT_MAX) && within(v[4], CREATOR_FIT_TILT_MAX);
}

static int find(FitKey k) {
    for (int i = 0; i < n_lines; i++)
        if (lines[i].k.kind == k.kind && lines[i].k.face == k.face && lines[i].k.item == k.item && lines[i].k.styles == k.styles) return i;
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
    char name[9], hash[17];
    int face, item, v[5], end = 0, kind = 0;
    // a field is at most 6 characters, so no number overflows an int; a longer one leaves digits behind and fails
    if (sscanf(s, "%8s %6d %6d %6d %6d %6d %6d %6d%n", name, &face, &item, &v[0], &v[1], &v[2], &v[3], &v[4], &end) != 8) return 0;
    while (kind < KINDS && strcmp(name, kind_name[kind])) kind++;
    if (kind == KINDS || !key_ok(kind, face, item) || !values_ok(v)) return 0;
    uint64_t styles = 0;
    if (kind != KIND_HAIR) {
        int more = 0;
        if (sscanf(s + end, " %16[0-9a-f]%n", hash, &more) != 1 || strlen(hash) != 16) return 0;
        styles = strtoull(hash, NULL, 16);
        end += more;
    }
    if (s[end + (int)strspn(s + end, " \t\r\n")]) return 0;
    *l = (FitLine){{(uint16_t)kind, (uint16_t)face, (uint16_t)item, styles}, {(int16_t)v[0], (int16_t)v[1], (int16_t)v[2], (int16_t)v[3], (int16_t)v[4]}};
    return 1;
}

static void read_file(void) {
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
    const char *why = !empty && strcmp(s, FIT_HEAD) && strcmp(s, FIT_HEAD_1) ? "does not start with \"" FIT_HEAD "\" or \"" FIT_HEAD_1 "\"" : NULL;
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
            int at = find(l.k);   // written twice: the later line counts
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

static void count_hair(void) {
    int n = 0;
    for (int i = 0; i < n_lines; i++) n += lines[i].k.kind == KIND_HAIR;
    __atomic_store_n(&n_hair, n, __ATOMIC_RELEASE);
}

static void load(void) {
    if (state != FIT_UNREAD) return;
    read_file();
    count_hair();
}

int creator_fit_any(void) {
    if (__atomic_load_n(&n_hair, __ATOMIC_ACQUIRE) < 0) {
        plat_mutex_lock(&fit_file_lock);
        load();
        plat_mutex_unlock(&fit_file_lock);
    }
    return __atomic_load_n(&n_hair, __ATOMIC_ACQUIRE) > 0;
}

static int get(FitKey k, CreatorFit *out) {
    plat_mutex_lock(&fit_file_lock);
    load();
    int i = find(k);
    *out = i >= 0 ? lines[i].v : unchanged;
    plat_mutex_unlock(&fit_file_lock);
    return i >= 0;
}

static int put(FitKey k, CreatorFit v) {
    const int n[5] = {v.size, v.x, v.y, v.z, v.tilt};
    if (!values_ok(n)) return 0;
    plat_mutex_lock(&fit_file_lock);
    load();
    int i = find(k), keep = memcmp(&v, &unchanged, sizeof v) != 0;
    if (i >= 0 ? memcmp(&lines[i].v, &v, sizeof v) != 0 : keep) {
        if (i >= 0) {
            drop(i);
        } else if (n_lines == FIT_MAX) {
            rt_log("creator fit: %s has %d lines: %s %u on face %u, changed the longest time ago, is dropped", FIT_NAME, FIT_MAX,
                   kind_name[lines[0].k.kind], lines[0].k.item, lines[0].k.face);
            drop(0);
        }
        if (keep) lines[n_lines++] = (FitLine){k, v};
        count_hair();
        __atomic_store_n(&changed_at, frame_step_ticks(), __ATOMIC_RELAXED);
        __atomic_store_n(&dirty, 1, __ATOMIC_RELEASE);
        __atomic_fetch_add(&changes, 1, __ATOMIC_RELEASE);
    }
    plat_mutex_unlock(&fit_file_lock);
    return 1;
}

int creator_fit_get(uint32_t face, uint32_t item, CreatorFit *out) { return get((FitKey){KIND_HAIR, (uint16_t)face, (uint16_t)item, 0}, out); }
int creator_fit_put(uint32_t face, uint32_t item, CreatorFit v) {
    return key_ok(KIND_HAIR, face, item) && put((FitKey){KIND_HAIR, (uint16_t)face, (uint16_t)item, 0}, v);
}
int creator_fit_get_facial(uint32_t face, int beard, uint32_t style, uint64_t styles, CreatorFit *out) {
    return get((FitKey){beard ? KIND_BEARD : KIND_MUSTACHE, (uint16_t)face, (uint16_t)style, styles}, out);
}
int creator_fit_put_facial(uint32_t face, int beard, uint32_t style, uint64_t styles, CreatorFit v) {
    int kind = beard ? KIND_BEARD : KIND_MUSTACHE;
    return key_ok(kind, face, style) && put((FitKey){(uint16_t)kind, (uint16_t)face, (uint16_t)style, styles}, v);
}

uint32_t creator_fit_changes(void) { return __atomic_load_n(&changes, __ATOMIC_ACQUIRE); }

void creator_fit_flush(void) {
    if (!__atomic_load_n(&dirty, __ATOMIC_ACQUIRE)) return;
    plat_mutex_lock(&fit_file_lock);
    char path[ROMFS_MOD_PATH_CAP];
    if (__atomic_exchange_n(&dirty, 0, __ATOMIC_ACQ_REL) && state == FIT_READ && fit_path(path, sizeof path)) {
        static char buf[sizeof FIT_HEAD + FIT_MAX * FIT_LINE];
        int n = snprintf(buf, sizeof buf, FIT_HEAD "\n");
        for (int i = 0; i < n_lines; i++) {
            const FitLine *l = &lines[i];
            n += snprintf(buf + n, sizeof buf - (size_t)n, "%s %u %u %d %d %d %d %d", kind_name[l->k.kind], l->k.face, l->k.item, l->v.size, l->v.x, l->v.y, l->v.z, l->v.tilt);
            n += l->k.kind == KIND_HAIR ? snprintf(buf + n, sizeof buf - (size_t)n, "\n") : snprintf(buf + n, sizeof buf - (size_t)n, " %016llx\n", (unsigned long long)l->k.styles);
        }
        if (!plat_file_write_atomic(path, buf, (size_t)n)) rt_log("creator fit: cannot write %s", path);
    }
    plat_mutex_unlock(&fit_file_lock);
}

void creator_fit_present(void) {
    if (__atomic_load_n(&dirty, __ATOMIC_ACQUIRE) && frame_step_ticks() - __atomic_load_n(&changed_at, __ATOMIC_RELAXED) >= FIT_IDLE)
        creator_fit_flush();
}
