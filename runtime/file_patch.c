// File patches (docs/file-patches.md): a mod changes a file of the game's archive by shipping <path>.xpatch instead of
// the file. The patch says which of the game's bytes go where and adds the mod's own bytes in between, so a mod never
// carries the game's content. The game's copy is read from the archive (runtime/rom_archive.c), the patch put on it
// once, and the result kept in <profile>/file-patches/ for the game to open in place of its own copy.
//
// Layout (little-endian):
//   0  "XPAT"   4  u32 version (1)
//   8  u32 size of the game's copy it was made from      12  u64 FNV-1a of that copy
//   20 u32 size of the result                            24  u64 FNV-1a of the result
//   32 operations to the end: 1 = copy (u32 offset, u32 length) from the game's copy; 2 = add (u32 length, the bytes)
#include "file_patch.h"
#ifndef FILE_PATCH_NO_SERVE
#include "rom_archive.h"
#include "host.h"
#include "platform/platform.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HEAD 32
#define OUT_MAX ((1u << 30) - 1)   // plat_file_read reads files below 1 GiB: a result is read back at the next start

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t rd64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }

static uint64_t fnv64(const uint8_t *p, size_t n) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x100000001b3ull;
    return h;
}

// 1 when patch is a file patch made from src; else 0 with the reason in why.
static int fits(const uint8_t *patch, size_t patch_n, const uint8_t *src, size_t src_n, char *why, size_t cap) {
    if (patch_n < HEAD || memcmp(patch, "XPAT", 4) || rd32(patch + 4) != 1) {
        snprintf(why, cap, "not a file patch of version 1");
        return 0;
    }
    if (rd32(patch + 8) != src_n || rd64(patch + 12) != fnv64(src, src_n)) {
        snprintf(why, cap, "made from another copy of the file (another game version, or another mod's copy)");
        return 0;
    }
    return 1;
}

// The result of a patch that fits src (checked first with fits): a new buffer, or NULL with the reason in why.
static uint8_t *build(const uint8_t *patch, size_t patch_n, const uint8_t *src, size_t src_n, size_t *out_n, char *why,
                      size_t cap) {
    uint32_t want = rd32(patch + 20);
    if (want > OUT_MAX) {
        snprintf(why, cap, "damaged (a result of %u bytes)", want);
        return NULL;
    }
    uint8_t *out = malloc(want ? want : 1);
    if (!out) {
        snprintf(why, cap, "out of memory");
        return NULL;
    }
    size_t at = HEAD, o = 0;
    while (at < patch_n) {
        uint8_t op = patch[at++];
        if (op == 1 && patch_n - at >= 8) {
            uint32_t off = rd32(patch + at), len = rd32(patch + at + 4);
            at += 8;
            if ((uint64_t)off + len > src_n || len > want - o) break;
            memcpy(out + o, src + off, len);
            o += len;
        } else if (op == 2 && patch_n - at >= 4) {
            uint32_t len = rd32(patch + at);
            at += 4;
            if (len > patch_n - at || len > want - o) break;
            memcpy(out + o, patch + at, len);
            at += len;
            o += len;
        } else {
            break;
        }
    }
    if (at != patch_n || o != want || rd64(patch + 24) != fnv64(out, o)) {
        snprintf(why, cap, "damaged (its operations don't make the file it names)");
        free(out);
        return NULL;
    }
    *out_n = o;
    return out;
}

uint8_t *file_patch_apply(const uint8_t *patch, size_t patch_n, const uint8_t *src, size_t src_n, size_t *out_n,
                          char *why, size_t cap) {
    return fits(patch, patch_n, src, src_n, why, cap) ? build(patch, patch_n, src, src_n, out_n, why, cap) : NULL;
}

#ifndef FILE_PATCH_NO_SERVE   // tests/file_patch_check.c: the patch alone
// What was served for a key from a patch since the mod map was last rebuilt (romfs_mods.c's rebuild calls
// file_patch_forget when the list changes or a mod is updated in place, as it forgets its merged tables). The key and
// the patch's host path both decide. Grows as files are opened, so a key is built once. A failure is kept like a
// success (the patch can't be read, doesn't fit the game's copy, is damaged, or its result can't be written), so a
// file that can't be patched costs one try per rebuild; only the archive not being readable yet (not mounted) and out
// of memory are tried again at the next open.
typedef struct { char *key, *patch, *path; } Served;
static Served *served;
static int nserved, served_cap;
static uint32_t served_gen;                // bumped by file_patch_forget: a build started before it is not kept
static PlatMutex lock = PLAT_MUTEX_INIT;   // guards served / nserved; never held while a file is read or written

// Under lock: what was served for key from patch_host (path copied to out), 1 or 0; -1 when it is not known yet.
static int served_answer(const char *key, const char *patch_host, char *out, size_t cap) {
    for (int i = 0; i < nserved; i++)
        if (!strcmp(served[i].key, key) && !strcmp(served[i].patch, patch_host)) {
            int ok = served[i].path && strlen(served[i].path) < cap;
            if (ok) strcpy(out, served[i].path);
            return ok;
        }
    return -1;
}

// Under lock: remembers what was served (path NULL: nothing). 0 when out of memory (the next open builds it again).
static int served_add(const char *key, const char *patch_host, const char *path) {
    if (nserved == served_cap) {
        int cap = served_cap ? served_cap * 2 : 64;
        Served *v = realloc(served, (size_t)cap * sizeof *v);
        if (!v) return 0;
        served = v;
        served_cap = cap;
    }
    Served s = {strdup(key), strdup(patch_host), path ? strdup(path) : NULL};
    if (!s.key || !s.patch || (path && !s.path)) {
        free(s.key);
        free(s.patch);
        free(s.path);
        return 0;
    }
    served[nserved++] = s;
    return 1;
}

// Under lock: forgets what was served for key from patch_host.
static void served_forget(const char *key, const char *patch_host) {
    for (int i = 0; i < nserved; i++)
        if (!strcmp(served[i].key, key) && !strcmp(served[i].patch, patch_host)) {
            free(served[i].key);
            free(served[i].patch);
            free(served[i].path);
            served[i] = served[--nserved];
            return;
        }
}

void file_patch_forget(void) {
    plat_mutex_lock(&lock);
    served_gen++;
    for (int i = 0; i < nserved; i++) {
        free(served[i].key);
        free(served[i].patch);
        free(served[i].path);
    }
    nserved = 0;
    plat_mutex_unlock(&lock);
}

// 1 when path already holds the result patch names (its size and hash): an earlier start wrote it, and it is served
// without writing it again. A missing or damaged one is made again.
static int output_matches(const char *path, const uint8_t *patch) {
    uint32_t want = rd32(patch + 20);
    if (plat_file_size(path) != (int64_t)want) return 0;
    if (!want) return rd64(patch + 24) == fnv64(NULL, 0);   // plat_file_read gives no buffer for an empty file
    uint64_t n = 0;
    uint8_t *have = plat_file_read(path, &n);
    int ok = have && n == want && fnv64(have, (size_t)n) == rd64(patch + 24);
    free(have);
    return ok;
}

int file_patch_serve(const char *key, const char *patch_host, const char *mod, int lower, char *out, size_t cap) {
    const RtConfig *cfg = rt_config();
    if (!key || !patch_host || !out || !cfg || !cfg->profile) return 0;
    int tries = 0;
again:
    plat_mutex_lock(&lock);
    int known = served_answer(key, patch_host, out, cap);
    uint32_t gen = served_gen;
    plat_mutex_unlock(&lock);
    if (known == 0) return 0;
    if (known > 0) {
        if (plat_file_exists(out)) return 1;   // any file kind: a cloud placeholder is one too
        // its output was deleted while the game runs (the folder cleared by hand): made again, so a file claimed for
        // the game always opens
        plat_mutex_lock(&lock);
        served_forget(key, patch_host);
        plat_mutex_unlock(&lock);
    }
    // The first open: built without the lock, so opens of other files (patched ones already served included) never
    // wait on the archive read, the patch and the write. Two threads opening one file at once may both build it; the
    // first to finish is remembered and served to both.
    char why[200] = "", path[1200];
    size_t src_n = 0, res_n = 0;
    uint64_t patch_n = 0;
    uint8_t *patch = plat_file_read(patch_host, &patch_n), *res = NULL;
    uint8_t *src = patch ? rom_archive_file(key, &src_n) : NULL;
    int ok = 0, reused = 0, lasting = 1;
    if (!patch) snprintf(why, sizeof why, "the patch can't be read, or is empty");
    else if (!src) snprintf(why, sizeof why, "the game's archive has no such file, or isn't mounted yet"), lasting = 0;
    else if (!fits(patch, (size_t)patch_n, src, src_n, why, sizeof why)) {}
    else {
        // <profile>/file-patches/<mod id>/<key>, the key's folders kept, so no two mods' or keys' results share a name
        // (a key comes from the mod's own folder walk: no "." or ".." parts)
        int w = snprintf(path, sizeof path, "%s/file-patches/%s/%s", cfg->profile, mod ? mod : "mod", key);
        if (w <= 0 || (size_t)w >= sizeof path || (size_t)w >= cap) {
            snprintf(why, sizeof why, "its path is too long");
        } else if (output_matches(path, patch)) {
            ok = reused = 1;
            res_n = rd32(patch + 20);
        } else if ((res = build(patch, (size_t)patch_n, src, src_n, &res_n, why, sizeof why))) {
            char dir[sizeof path];
            snprintf(dir, sizeof dir, "%s", path);
            *strrchr(dir, '/') = 0;
            plat_file_mkdir_p(dir);
            plat_mutex_lock(&lock);
            int moved = served_gen != gen;
            plat_mutex_unlock(&lock);
            if (moved && ++tries < 3) {
                // the mod map was rebuilt while this was built from the patch as it was: built again from the
                // current one, so an older result rarely lands over what a newer open made. A rebuild between this
                // check and the write can still let it land; the check after the write then drops the key's entry,
                // so at most one open reads the older result and the next open makes it again.
                free(src);
                free(patch);
                free(res);
                goto again;
            }
            if (plat_file_write_atomic(path, res, res_n)) ok = 1;
            else snprintf(why, sizeof why, "the result can't be written: %s", path);
        } else {
            lasting = strcmp(why, "out of memory") != 0;   // else damaged
        }
    }
    free(src);
    free(patch);
    free(res);
    plat_mutex_lock(&lock);
    if (served_gen != gen) {
        // the mod map was rebuilt while this was built (a mod updated in place): nothing of it is kept, and an answer
        // a thread built after the rebuild is dropped too, since this build may have written over its result; the
        // next open builds or checks it again against the current patch
        served_forget(key, patch_host);
        known = -1;
    } else {
        // another thread finished first: its answer for both, unless it failed and this one didn't
        known = served_answer(key, patch_host, out, cap);
        if (known == 0 && ok) {
            served_forget(key, patch_host);
            known = -1;
        }
        if (known < 0 && (ok || lasting)) served_add(key, patch_host, ok ? path : NULL);
    }
    plat_mutex_unlock(&lock);
    if (known >= 0) return known;
    if (ok) strcpy(out, path);
    static int logged;   // one entry per file a patch was tried on, the first 64 of a run (as romfs_mods.c's claims)
    int n = __atomic_add_fetch(&logged, 1, __ATOMIC_RELAXED);
    if (n == 65) rt_log("file patches: more files patched or not; not logged");
    if (n > 64) return ok;
    if (ok) {
        rt_log("file patches: %s from %s's patch (%zu bytes from the game's %zu%s)", key, mod ? mod : "a mod", res_n,
               src_n, reused ? ", written at an earlier start" : "");
    } else {
        // romfs_mods.c's lookup then serves the whole copy below the patch, if a mod has one
        rt_log("file patches: %s's patch for %s is not used (%s); the whole copy below it, or the game's own, is read",
               mod ? mod : "a mod", key, why);
    }
    if (lower > 0)
        rt_log("file patches: %d lower mod(s)' patch for %s left out (only the top mod's patch is put on a file)", lower,
               key);
    return ok;
}
#endif
