// In-game updates, the download and the switch: update_get.h says what it does and which files it keeps. One worker
// thread at a time does the slow parts (download, checksum, unpack, removing old packages); the screens only read
// upg_status snapshots, and nothing here touches the network on the main or render thread.
#include "update_get.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif
#include "host.h"
#include "mod_fetch.h"
#include "mod_zip.h"
#include "platform/platform.h"
#include "sha256.h"

#define UPG_PATH 4400
#define UPG_READY_FILE "xcx-ready.json"       // in a package that is whole and checked: it installs at the next quit
#define UPG_STARTED_FILE "xcx-started.json"   // written, with the time, as the game starts the helper from it
// A started package with no answer from its helper (result.json) counts as tried after this long: the helper was
// refused (another helper ran) or ended without writing (killed, power cut). Its longest run is a 10 minute wait for
// the game and a rebuild of some minutes.
#define UPG_HELPER_SECONDS (2 * 3600)
// Room the update needs on the game's disk, besides the download: the unpacked package (Windows: about 3.7 times the
// zip, so 4) and the helper's rebuild (the new exe and its build files before the old ones go).
#define UPG_UNPACK_FACTOR 4
#define UPG_BUILD_ROOM ((uint64_t)2 << 30)
#define UPG_MAX_ASSET ((uint64_t)2 << 30)   // a package the release lists bigger than this is refused (no size: the cap)
#define UPG_BUF (1 << 16)                    // bytes per read when copying a test file and computing the checksum

static PlatMutex g_upg_mu;
static UpgStatus g_upg_st;          // under g_upg_mu
// The player stopped the work that runs. Set under g_upg_mu, read by the worker between reads without it: a stale read
// only means one more 64 KB step before it stops.
static volatile int g_upg_stop;
static bool g_upg_running;          // a download worker runs (under g_upg_mu)
static int g_upg_cleaners;          // threads removing old or dropped packages (under g_upg_mu): a download waits for 0
static char g_upg_tried[32];        // the start found this version's install ended without it (under g_upg_mu)
static bool g_upg_restart_asked;    // Restart and update closed the game (under g_upg_mu): a quit that can't start the
                                    // helper restarts the game instead of leaving it closed
static bool g_upg_scanned;          // the update folder was looked at for a ready package (under g_upg_mu)
static UpdAsset g_upg_asset;        // the package the worker fetches
static char g_upg_dir[UPG_PATH];    // <game>/update; tests set it first
static const char *g_upg_installed_test;   // tests: the installed version instead of rt_port_version

// ---- small helpers

static void upg_dir_once(void) {
    if (!g_upg_dir[0]) upd_folder(g_upg_dir, sizeof g_upg_dir);
}

static void upg_have(char *out, size_t n) {
    if (g_upg_installed_test) snprintf(out, n, "%s", g_upg_installed_test);
    else upd_installed(out, n);
}

// Whether name ends with suffix, ignoring case.
static bool upg_ends_with(const char *name, const char *suffix) {
    size_t n = strlen(name), k = strlen(suffix);
    if (n < k) return false;
    for (size_t i = 0; i < k; i++) {
        char a = name[n - k + i], b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

// A version as it may appear in a folder name: digits and dots only ("0.2.1"); false for anything else.
static bool upg_plain_version(const char *v) {
    if (!*v || strlen(v) >= 32) return false;
    for (const char *c = v; *c; c++)
        if (!((*c >= '0' && *c <= '9') || *c == '.')) return false;
    return true;
}

static void upg_rm_dir(const char *path);
static int upg_rm_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    char p[UPG_PATH];
    if ((size_t)snprintf(p, sizeof p, "%s/%s", (const char *)ctx, name) >= sizeof p) return 1;
    if (kind == PLAT_FS_DIR) upg_rm_dir(p);
    else if (kind == PLAT_FS_LINK) { if (plat_fs_unlink(p)) plat_fs_rmdir(p); }   // a link itself, never what it points to
    else plat_fs_unlink(p);
    return 1;
}
// A folder the listing says is one: what is in it, then the folder.
static void upg_rm_dir(const char *path) {
    plat_fs_list(path, upg_rm_entry, (void *)path);
    plat_fs_rmdir(path);
}
// Removes a folder and everything in it (links are removed, not followed). Quiet: what can't go stays.
static void upg_rm_tree(const char *path) {
    int kind = plat_fs_kind(path);
    if (kind == PLAT_FS_MISSING) return;
    if (kind != PLAT_FS_DIR) { if (plat_fs_unlink(path)) plat_fs_rmdir(path); return; }
    upg_rm_dir(path);
}

static void upg_set(UpgState s, uint64_t done, uint64_t total) {
    plat_mutex_lock(&g_upg_mu);
    g_upg_st.state = s;
    g_upg_st.done = done;
    g_upg_st.total = total;
    plat_mutex_unlock(&g_upg_mu);
}

static void upg_finish(UpgState s, UpgError e, const char *detail, uint64_t need) {
    char dl[UPG_PATH];
    snprintf(dl, sizeof dl, "%s/download", g_upg_dir);
    plat_fs_rmdir(dl);   // the download's folder, when nothing is left in it
    plat_mutex_lock(&g_upg_mu);
    g_upg_st.state = s;
    g_upg_st.error = e;
    g_upg_st.need = need;
    g_upg_running = false;
    char ver[sizeof g_upg_st.version];
    memcpy(ver, g_upg_st.version, sizeof ver);
    plat_mutex_unlock(&g_upg_mu);
    if (s == UPG_READY) rt_log("update: %s is ready; it installs when the game quits", ver);
    else if (e == UPG_ERR_CANCELLED) rt_log("update: stopped");
    else if (e) rt_log("update: the download of %s failed: %s", ver, detail ? detail : "");
}

// ---- the asset

const UpdAsset *upg_asset(const UpdRelease *r) {
    if (!r) return NULL;
    for (int i = 0; i < r->asset_count; i++) {
        const UpdAsset *a = &r->assets[i];
        if (!a->sha256[0] || !a->url[0]) continue;   // no digest: nothing to check it by, so not offered
        if (a->size > UPG_MAX_ASSET) continue;
        // the name becomes a file name in update/download/: never a path (GitHub's asset names have no slashes)
        if (!a->name[0] || a->name[0] == '.' || strpbrk(a->name, "/\\:")) continue;
#ifdef _WIN32
        if (strstr(a->name, "windows") && upg_ends_with(a->name, ".zip")) return a;
#else
        if (upg_ends_with(a->name, ".AppImage")) return a;
#endif
    }
    return NULL;
}

bool upg_offered(const UpdRelease *r) { return !upd_launcher() && upg_asset(r) && upg_plain_version(r->version); }

// ---- the download

typedef struct { uint64_t total; } UpgProg;
static void upg_on_progress(uint64_t done, uint64_t total, void *ctx) {
    UpgProg *p = ctx;
    upg_set(UPG_DOWNLOADING, done, total ? total : p->total);
}

// file:<path>, which update_check.c lets through only from a test feed (XCX_UPDATE_FEED): copied in 64 KB steps, so the
// progress and the stop work as for a real download. XCX_UPDATE_TEST_SLOW_MS waits that long after each step.
static const char *upg_copy_local(const char *src, const char *dst, uint64_t max, UpgProg *p, int *unreachable,
                                  uint8_t *buf) {
    PlatFile *in = plat_file_open(src);
    if (!in) { *unreachable = 1; return "the test file is missing"; }
    int ferr = 0;
    PlatFile *out = plat_fs_create(dst, &ferr);
    if (!out) { plat_file_close(in); return MOD_FETCH_WRITE_FAILED; }
    char slow_s[16] = "";
    plat_getenv("XCX_UPDATE_TEST_SLOW_MS", slow_s, sizeof slow_s);
    uint32_t slow = (uint32_t)strtoul(slow_s, NULL, 10);
    uint64_t off = 0;
    const char *err = NULL;
    for (;;) {
        if (g_upg_stop) { err = MOD_FETCH_STOPPED; break; }
        int64_t got = plat_file_pread(in, buf, UPG_BUF, off);
        if (got < 0) { err = "the test file could not be read"; break; }
        if (!got) break;
        if (off + (uint64_t)got > max) { err = MOD_FETCH_TOO_BIG; break; }
        if (plat_file_pwrite(out, buf, (uint32_t)got, off) != got) { err = MOD_FETCH_WRITE_FAILED; break; }
        off += (uint64_t)got;
        upg_on_progress(off, 0, p);
        if (slow) plat_sleep_ms(slow);
    }
    plat_file_close(in);
    plat_file_close(out);
    if (err) plat_fs_unlink(dst);
    return err;
}

static const char *upg_fetch(const char *url, const char *path, uint64_t max, UpgProg *p, int *unreachable,
                             uint8_t *buf) {
    *unreachable = 0;
    if (!strncmp(url, "file:", 5)) return upg_copy_local(url + 5, path, max, p, unreachable, buf);
    return mod_fetch_ex(url, path, max, upg_on_progress, p, &g_upg_stop, unreachable);
}

// The SHA-256 of the file at path, as lower-case hex; its size into *size. False when it can't be read or was stopped.
static bool upg_file_sha(const char *path, char out[65], uint64_t *size, uint64_t total, uint8_t *buf) {
    PlatFile *f = plat_file_open(path);
    if (!f) return false;
    Sha256 s;
    sha256_init(&s);
    uint64_t off = 0;
    bool ok = true;
    for (;;) {
        if (g_upg_stop) { ok = false; break; }
        int64_t got = plat_file_pread(f, buf, UPG_BUF, off);
        if (got < 0) { ok = false; break; }
        if (!got) break;
        sha256_update(&s, buf, (size_t)got);
        off += (uint64_t)got;
        if (!(off & ((1u << 22) - 1))) upg_set(UPG_VERIFYING, off, total);   // every 4 MB
    }
    plat_file_close(f);
    if (!ok) return false;
    uint8_t d[32];
    sha256_final(&s, d);
    for (int i = 0; i < 32; i++) snprintf(out + 2 * i, 3, "%02x", d[i]);
    *size = off;
    return true;
}

#ifdef _WIN32   // only the Windows package is unpacked; the AppImage is put in place whole
static int upg_on_unpack(uint32_t done, uint32_t total, void *ctx) {
    (void)ctx;
    upg_set(UPG_UNPACKING, done, total);
    return !g_upg_stop;
}
#endif

static UpgError upg_fetch_error(const char *err, int unreachable) {
    if (!strcmp(err, MOD_FETCH_STOPPED)) return UPG_ERR_CANCELLED;
    if (unreachable) return UPG_ERR_OFFLINE;
    if (!strcmp(err, MOD_FETCH_WRITE_FAILED) || !strcmp(err, MOD_FETCH_NOT_SAVED)) return UPG_ERR_WRITE;
    if (!strcmp(err, MOD_FETCH_TOO_BIG)) return UPG_ERR_CHECKSUM;   // more bytes than the release lists
    return UPG_ERR_DOWNLOAD;
}

static void upg_work(uint8_t *buf);
static void upg_worker(void *arg) {
    (void)arg;
    uint8_t *buf = malloc(UPG_BUF);   // the copy's and the checksum's reads
    if (!buf) { upg_finish(UPG_FAILED, UPG_ERR_WRITE, "out of memory", 0); return; }
    upg_work(buf);
    free(buf);
}

static void upg_work(uint8_t *buf) {
    UpdAsset a = g_upg_asset;
    char ver[32], part[UPG_PATH], dl[UPG_PATH], out_part[UPG_PATH], out[UPG_PATH], file[UPG_PATH];
    plat_mutex_lock(&g_upg_mu);
    snprintf(ver, sizeof ver, "%s", g_upg_st.version);
    plat_mutex_unlock(&g_upg_mu);
    snprintf(dl, sizeof dl, "%s/download", g_upg_dir);
    snprintf(part, sizeof part, "%s/%s.part", dl, a.name);
    snprintf(out_part, sizeof out_part, "%s/setup-%s.part", g_upg_dir, ver);
    snprintf(out, sizeof out, "%s/setup-%s", g_upg_dir, ver);
    for (;;) {   // the start's cleanup (or a dropped package's removal) ends first: it may remove download/
        plat_mutex_lock(&g_upg_mu);
        bool cleaning = g_upg_cleaners > 0;
        plat_mutex_unlock(&g_upg_mu);
        if (!cleaning) break;
        if (g_upg_stop) { upg_finish(UPG_IDLE, UPG_ERR_CANCELLED, "stopped", 0); return; }
        plat_sleep_ms(50);
    }
    plat_file_mkdir_p(dl);
    // room first: the download, the unpacked package and the rebuild (an unknown free size does not stop it)
#ifdef _WIN32
    uint64_t need = a.size + a.size * UPG_UNPACK_FACTOR + UPG_BUILD_ROOM;
#else
    uint64_t need = a.size + UPG_BUILD_ROOM;
#endif
    int64_t free_b = plat_disk_free(g_upg_dir);
    if (free_b >= 0 && (uint64_t)free_b < need) {
        char d[160];
        snprintf(d, sizeof d, "%.1f GB free on the game's disk, %.1f GB needed", free_b / 1e9, need / 1e9);
        upg_finish(UPG_FAILED, UPG_ERR_DISK, d, need);
        return;
    }
    plat_fs_unlink(part);
    upg_rm_tree(out_part);
    UpgProg p = {a.size};
    upg_set(UPG_DOWNLOADING, 0, a.size);
    rt_log("update: downloading %s (%llu bytes)", a.name, (unsigned long long)a.size);
    int unreachable = 0;
    const char *err = upg_fetch(a.url, part, a.size ? a.size : UPG_MAX_ASSET, &p, &unreachable, buf);
    if (err) {
        plat_fs_unlink(part);
        UpgError e = upg_fetch_error(err, unreachable);
        upg_finish(e == UPG_ERR_CANCELLED ? UPG_IDLE : UPG_FAILED, e, err, 0);
        return;
    }
    upg_set(UPG_VERIFYING, 0, a.size);
    char got[65];
    uint64_t got_size = 0;
    if (!upg_file_sha(part, got, &got_size, a.size, buf)) {
        plat_fs_unlink(part);
        if (g_upg_stop) upg_finish(UPG_IDLE, UPG_ERR_CANCELLED, "stopped", 0);
        else upg_finish(UPG_FAILED, UPG_ERR_WRITE, "the download could not be read back", 0);
        return;
    }
    if (strcmp(got, a.sha256) || (a.size && got_size != a.size)) {
        plat_fs_unlink(part);
        char d[160];
        snprintf(d, sizeof d, "SHA-256 %.16s... (%llu bytes), the release lists %.16s... (%llu bytes)", got,
                 (unsigned long long)got_size, a.sha256, (unsigned long long)a.size);
        upg_finish(UPG_FAILED, UPG_ERR_CHECKSUM, d, 0);
        return;
    }
    rt_log("update: %s matches the release's SHA-256", a.name);
    if (plat_fs_mkdir(out_part)) { plat_fs_unlink(part); upg_finish(UPG_FAILED, UPG_ERR_WRITE, "the update folder could not be made", 0); return; }
#ifdef _WIN32
    upg_set(UPG_UNPACKING, 0, 0);
    uint64_t zsize = 0;
    uint8_t *zip = plat_file_read(part, &zsize);
    err = !zip ? "the download could not be read back" : mod_zip_unpack_all(zip, (size_t)zsize, out_part, 1, upg_on_unpack, NULL);
    plat_fs_unlink(part);
    if (err) {
        free(zip);
        upg_rm_tree(out_part);
        UpgError e = !zip                                ? UPG_ERR_WRITE
                     : !strcmp(err, MOD_ZIP_STOPPED)      ? UPG_ERR_CANCELLED
                     : !strcmp(err, MOD_ZIP_WRITE_FAILED) ? UPG_ERR_WRITE
                                                          : UPG_ERR_DAMAGED;
        upg_finish(e == UPG_ERR_CANCELLED ? UPG_IDLE : UPG_FAILED, e, err, 0);
        return;
    }
    free(zip);
    snprintf(file, sizeof file, "%s/python/python.exe", out_part);
    if (plat_fs_kind(file) != PLAT_FS_FILE) {
        upg_rm_tree(out_part);
        upg_finish(UPG_FAILED, UPG_ERR_DAMAGED, "the package has no python/python.exe", 0);
        return;
    }
#else
    snprintf(file, sizeof file, "%s/XCX-Setup.AppImage", out_part);
    if (plat_fs_rename(part, file, 1) || chmod(file, 0755)) {
        plat_fs_unlink(part);
        upg_rm_tree(out_part);
        upg_finish(UPG_FAILED, UPG_ERR_WRITE, "the package could not be put in place", 0);
        return;
    }
#endif
    char ready[400];
    int n = snprintf(ready, sizeof ready, "{\"version\":\"%s\",\"asset\":\"%s\",\"sha256\":\"%s\"}\n", ver, a.name, a.sha256);
    snprintf(file, sizeof file, "%s/" UPG_READY_FILE, out_part);
    // an older try of the same version that never became ready, or one dropped or tried before (a helper that still
    // ran from it, which needs the player to start the game during the rebuild, keeps the files it has open)
    upg_rm_tree(out);
    if (!plat_file_write_atomic(file, ready, (size_t)n) || plat_fs_rename(out_part, out, 1)) {
        upg_rm_tree(out_part);
        upg_finish(UPG_FAILED, UPG_ERR_WRITE, "the package could not be put in place", 0);
        return;
    }
    upg_finish(UPG_READY, UPG_ERR_NONE, NULL, 0);
}

// ---- the update folder at start: a ready package, an install that did not finish, and the leftovers

#define UPG_OLD_MAX 32   // folders removed per start; past that, the rest go at later starts

typedef struct {
    char ready[32], ready_sha[65];   // the newest ready package newer than the installed version, and its digest
    char tried[32];                  // the newest package whose install ended without bringing it
    char old[UPG_OLD_MAX][48];       // folders to remove
    int nold;
    char have[32];
    bool result;                     // the helper has written result.json
    int64_t result_ns;               // when (plat_file_stat's time: compared with other such times only)
} UpgScan;

static void upg_scan_old(UpgScan *s, const char *name) {
    if (s->nold < UPG_OLD_MAX) snprintf(s->old[s->nold++], sizeof s->old[0], "%s", name);
}

// The digest xcx-ready.json records (the worker writes it, in the one shape below); "" when it can't be read.
static void upg_ready_sha(const char *file, char out[65]) {
    out[0] = 0;
    uint64_t n = 0;
    char *t = (char *)plat_file_read(file, &n);
    if (!t) return;
    char *z = realloc(t, n + 1);
    if (!z) { free(t); return; }
    z[n] = 0;
    const char *p = strstr(z, "\"sha256\":\"");
    if (p && strlen(p + 10) >= 64) snprintf(out, 65, "%.64s", p + 10);
    free(z);
}

static int upg_scan_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    UpgScan *s = ctx;
    if (kind != PLAT_FS_DIR || strncmp(name, "setup-", 6) || strlen(name) >= sizeof s->old[0]) return 1;
    char v[48];
    snprintf(v, sizeof v, "%s", name + 6);
    bool part = upg_ends_with(v, ".part");
    if (part) v[strlen(v) - 5] = 0;
    if (!upg_plain_version(v)) return 1;
    if (part || upd_version_cmp(v, s->have) <= 0) {   // an unfinished download or drop, or a version this game has
        upg_scan_old(s, name);
        return 1;
    }
    char f[UPG_PATH];
    snprintf(f, sizeof f, "%s/%s/" UPG_STARTED_FILE, g_upg_dir, name);
    int64_t fsize = 0, started_ns = 0;
    if (plat_file_stat(f, &fsize, &started_ns)) {
        // The game started its helper at a quit (this mark counts before a ready mark left beside it), and this version
        // is still not installed. When the helper has written result.json since, or nothing has come for longer than
        // any helper runs, the install ended without it: the package goes, and the window says so. Before that the
        // helper may still run (it rebuilds for minutes), so the package stays as it is; it is not ready, so no quit
        // starts it again.
        char mark[64] = "";
        uint64_t n = 0;
        char *t = (char *)plat_file_read(f, &n);
        if (t) snprintf(mark, sizeof mark, "%.*s", (int)(n < sizeof mark ? n : sizeof mark - 1), t);
        free(t);
        const char *at = strstr(mark, "\"started_s\":");
        uint64_t started_s = at ? strtoull(at + 12, NULL, 10) : 0;
        uint64_t now_s = plat_unix_time_ns() / 1000000000u;
        if ((s->result && s->result_ns > started_ns) || now_s > started_s + UPG_HELPER_SECONDS) {
            upg_scan_old(s, name);
            if (!s->tried[0] || upd_version_cmp(v, s->tried) > 0) snprintf(s->tried, sizeof s->tried, "%s", v);
        }
        return 1;
    }
    snprintf(f, sizeof f, "%s/%s/" UPG_READY_FILE, g_upg_dir, name);
    if (plat_fs_kind(f) == PLAT_FS_FILE) {   // ready: the newest one counts, older ready ones go
        if (!s->ready[0] || upd_version_cmp(v, s->ready) > 0) {
            if (s->ready[0]) {
                char prev[48];
                snprintf(prev, sizeof prev, "setup-%s", s->ready);
                upg_scan_old(s, prev);
            }
            snprintf(s->ready, sizeof s->ready, "%s", v);
            upg_ready_sha(f, s->ready_sha);
        } else {
            upg_scan_old(s, name);
        }
        return 1;
    }
    upg_scan_old(s, name);   // a folder with neither mark is no package of ours to keep
    return 1;
}

static void upg_cleanup_thread(void *arg) {
    UpgScan *s = arg;
    for (int i = 0; i < s->nold; i++) {
        char p[UPG_PATH];
        snprintf(p, sizeof p, "%s/%s", g_upg_dir, s->old[i]);
        rt_log("update: removing %s", s->old[i]);
        upg_rm_tree(p);
    }
    char dl[UPG_PATH];
    snprintf(dl, sizeof dl, "%s/download", g_upg_dir);
    upg_rm_tree(dl);   // only .part files live there, and nothing downloads while this runs
    free(s);
    plat_mutex_lock(&g_upg_mu);
    g_upg_cleaners--;
    plat_mutex_unlock(&g_upg_mu);
}

// Once per run, before the first answer: a package left ready by an earlier run, an install that ended without its
// version, and what is left of finished updates. Cheap (one folder listing); the removal runs on a thread, which spawn
// false (at quit) leaves for the next start. Called with g_upg_mu held.
static void upg_scan_locked(bool spawn) {
    if (g_upg_scanned) return;
    g_upg_scanned = true;
    if (upd_launcher()) return;
    upg_dir_once();
    UpgScan *s = calloc(1, sizeof *s);
    if (!s) return;
    upg_have(s->have, sizeof s->have);
    char f[UPG_PATH];
    snprintf(f, sizeof f, "%s/result.json", g_upg_dir);
    int64_t fsize = 0;
    s->result = plat_file_stat(f, &fsize, &s->result_ns) != 0;
    plat_fs_list(g_upg_dir, upg_scan_entry, s);
    snprintf(g_upg_tried, sizeof g_upg_tried, "%s", s->tried);
    if (s->tried[0]) rt_log("update: the install of %s did not finish (update/result.json)", s->tried);
    if (s->ready[0] && g_upg_st.state == UPG_IDLE) {
        g_upg_st.state = UPG_READY;
        snprintf(g_upg_st.version, sizeof g_upg_st.version, "%s", s->ready);
        snprintf(g_upg_st.sha256, sizeof g_upg_st.sha256, "%s", s->ready_sha);
        rt_log("update: %s is ready from an earlier run; it installs when the game quits", s->ready);
    }
    snprintf(f, sizeof f, "%s/download", g_upg_dir);
    if (spawn && (s->nold || plat_fs_kind(f) == PLAT_FS_DIR) && !g_upg_running) {
        g_upg_cleaners++;
        if (!plat_thread_spawn(upg_cleanup_thread, s, "update-clean", 0)) { g_upg_cleaners--; free(s); }
    } else {
        free(s);
    }
}

static void upg_drop_thread(void *arg) {
    char *path = arg;
    upg_rm_tree(path);
    free(path);
    plat_mutex_lock(&g_upg_mu);
    g_upg_cleaners--;
    plat_mutex_unlock(&g_upg_mu);
}

// Takes the package of ver out of use at once: renamed to setup-<ver>.part, which every start removes, so a quit
// before the removal ends can't bring it back as ready (where the rename fails, its ready mark goes first). Then
// removed on a thread. Called with g_upg_mu held.
static void upg_drop_locked(const char *ver) {
    upg_dir_once();
    char from[UPG_PATH];
    snprintf(from, sizeof from, "%s/setup-%s", g_upg_dir, ver);
    char *gone = malloc(UPG_PATH);
    if (gone) snprintf(gone, UPG_PATH, "%s.part", from);
    if (!gone || plat_fs_kind(gone) != PLAT_FS_MISSING || plat_fs_rename(from, gone, 0)) {
        char mark[UPG_PATH];
        snprintf(mark, sizeof mark, "%s/" UPG_READY_FILE, from);
        plat_fs_unlink(mark);
        if (gone) snprintf(gone, UPG_PATH, "%s", from);
    }
    rt_log("update: the ready package of %s was dropped", ver);
    if (!gone) return;
    g_upg_cleaners++;
    if (!plat_thread_spawn(upg_drop_thread, gone, "update-drop", 0)) { g_upg_cleaners--; free(gone); }
}

// ---- the calls

void upg_scan(void) {
    plat_mutex_lock(&g_upg_mu);
    upg_scan_locked(true);
    plat_mutex_unlock(&g_upg_mu);
}

UpgStatus upg_status(void) {
    plat_mutex_lock(&g_upg_mu);
    upg_scan_locked(true);
    UpgStatus st = g_upg_st;
    plat_mutex_unlock(&g_upg_mu);
    return st;
}

bool upg_start(const UpdRelease *r) {
    const UpdAsset *a = upg_asset(r);
    if (!a || upd_launcher() || !upg_plain_version(r->version)) return false;
    plat_mutex_lock(&g_upg_mu);
    upg_scan_locked(true);
    bool same = g_upg_st.state == UPG_READY && !strcmp(g_upg_st.version, r->version) &&
                (!g_upg_st.sha256[0] || !strcmp(g_upg_st.sha256, a->sha256));
    if (g_upg_running || same) {
        plat_mutex_unlock(&g_upg_mu);
        return false;
    }
    // a package ready for another release (an older one, or this version published again with another file) goes:
    // only the one asked for installs at quit
    if (g_upg_st.state == UPG_READY) upg_drop_locked(g_upg_st.version);
    g_upg_running = true;
    g_upg_stop = 0;
    g_upg_asset = *a;
    memset(&g_upg_st, 0, sizeof g_upg_st);
    g_upg_st.state = UPG_DOWNLOADING;
    g_upg_st.total = a->size;
    snprintf(g_upg_st.version, sizeof g_upg_st.version, "%s", r->version);
    snprintf(g_upg_st.sha256, sizeof g_upg_st.sha256, "%s", a->sha256);
    plat_mutex_unlock(&g_upg_mu);
    upg_dir_once();
    if (!plat_thread_spawn(upg_worker, NULL, "update-get", 0)) {
        upg_finish(UPG_FAILED, UPG_ERR_WRITE, "the download thread did not start", 0);
        return false;
    }
    return true;
}

void upg_cancel(void) {
    plat_mutex_lock(&g_upg_mu);
    if (g_upg_running) {   // the worker sees it between reads and ends as UPG_IDLE / cancelled
        g_upg_stop = 1;
        plat_mutex_unlock(&g_upg_mu);
        rt_log("update: stop asked");
        return;
    }
    // the player does not want it: the package goes, and nothing runs at quit
    if (g_upg_st.state == UPG_READY) upg_drop_locked(g_upg_st.version);
    g_upg_st.state = UPG_IDLE;
    g_upg_st.error = UPG_ERR_CANCELLED;
    plat_mutex_unlock(&g_upg_mu);
}

// The program that runs the ready package's update mode, into exe.
static void upg_helper_exe(const char *setup, char *exe, size_t n) {
#ifdef _WIN32
    snprintf(exe, n, "%s/python/python.exe", setup);
#else
    snprintf(exe, n, "%s/XCX-Setup.AppImage", setup);   // AppRun: -m installer runs Setup's command line
#endif
}

#ifndef _WIN32
// The AppImage mounts itself through FUSE. Where that can't work (no /dev/fuse, or no fusermount on PATH, as in some
// containers) its runtime is asked to unpack itself into a temporary folder and run from there instead.
static bool upg_fuse_usable(void) {
    if (access("/dev/fuse", R_OK | W_OK)) return false;
    char path[4096];
    if (plat_getenv("PATH", path, sizeof path) <= 0) return false;
    char *save = NULL;
    for (char *dir = strtok_r(path, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
        char f[4200];
        snprintf(f, sizeof f, "%s/fusermount3", dir);
        if (!access(f, X_OK)) return true;
        snprintf(f, sizeof f, "%s/fusermount", dir);
        if (!access(f, X_OK)) return true;
    }
    return false;
}
#endif

bool upg_restart_now(void) {
    UpgStatus st = upg_status();
    if (st.state != UPG_READY) return false;
    char setup[UPG_PATH], exe[UPG_PATH];
    snprintf(setup, sizeof setup, "%s/setup-%s", g_upg_dir, st.version);
    upg_helper_exe(setup, exe, sizeof exe);
    if (plat_fs_kind(exe) != PLAT_FS_FILE) {   // the package lost its program: the game would close and not come back
        plat_mutex_lock(&g_upg_mu);
        upg_drop_locked(st.version);
        g_upg_st.state = UPG_FAILED;
        g_upg_st.error = UPG_ERR_DAMAGED;
        plat_mutex_unlock(&g_upg_mu);
        rt_log("update: the ready package of %s has no %s; it was dropped", st.version, exe);
        return false;
    }
    plat_mutex_lock(&g_upg_mu);
    g_upg_restart_asked = true;
    plat_mutex_unlock(&g_upg_mu);
    rt_log("update: restart to install %s", st.version);
    return true;
}

// The helper could not start after Restart and update closed the game: the game starts again as F1's Restart would,
// so the player is not left without it.
static void upg_restart_instead(void) {
    plat_mutex_lock(&g_upg_mu);
    bool asked = g_upg_restart_asked;
    plat_mutex_unlock(&g_upg_mu);
    if (!asked) return;
    rt_restart_release();
    rt_restart_game();
}

void upg_at_quit(void) {
    if (upd_launcher()) return;
    plat_mutex_lock(&g_upg_mu);
    upg_scan_locked(false);   // a quit before the first title screen: no cleanup thread that the exit would cut off
    UpgStatus st = g_upg_st;
    plat_mutex_unlock(&g_upg_mu);
    if (st.state != UPG_READY) return;
    char have[32];
    upg_have(have, sizeof have);
    if (upd_version_cmp(st.version, have) <= 0) return;
    if (upd_check_off()) {   // the window, and its Don't install, can't be reached with the check off
        rt_log("update: Check for updates is off; %s stays ready and installs once it is on again", st.version);
        return;
    }
    if (!rt_restart_claim()) {   // F1's Restart already started a copy: two games would race the helper
        rt_log("update: a restart is under way; %s installs at the next quit", st.version);
        return;
    }
    upg_dir_once();
    char setup[UPG_PATH], game[UPG_PATH], exe[UPG_PATH], pid[16], ready[UPG_PATH], started[UPG_PATH];
    snprintf(setup, sizeof setup, "%s/setup-%s", g_upg_dir, st.version);
    snprintf(game, sizeof game, "%s", g_upg_dir);
    char *sep = plat_last_sep(game);
    if (!sep) { upg_restart_instead(); return; }
    sep[sep == game || sep[-1] == ':' ? 1 : 0] = 0;   // the folder above update/, keeping the separator of a root
    snprintf(pid, sizeof pid, "%u", plat_process_id());
    upg_helper_exe(setup, exe, sizeof exe);
    const char *args[12];
    int k = 0;
#ifndef _WIN32
    if (!upg_fuse_usable()) args[k++] = "--appimage-extract-and-run";   // the runtime takes it; AppRun sees the rest
#endif
    const char *rest[] = {"-m", "installer", "--apply-update", "--dest", game, "--wait-pid", pid, "--relaunch", NULL};
    for (int i = 0; rest[i]; i++) args[k++] = rest[i];
    args[k] = NULL;
    // Marked as started, with the time, before it starts: the next start then knows this package was tried, and never
    // offers it as ready again (a failed install would otherwise run again at every quit). Its result.json says how it
    // ended. The ready mark goes once the helper runs; the start mark counts first where both are left.
    snprintf(ready, sizeof ready, "%s/" UPG_READY_FILE, setup);
    snprintf(started, sizeof started, "%s/" UPG_STARTED_FILE, setup);
    char mark[64];
    int n = snprintf(mark, sizeof mark, "{\"started_s\":%llu}\n",
                     (unsigned long long)(plat_unix_time_ns() / 1000000000u));
    if (!plat_file_write_atomic(started, mark, (size_t)n)) {
        rt_log("update: the package of %s could not be marked as started; it stays ready", st.version);
        upg_restart_instead();
        return;
    }
    int ok = plat_start_detached(exe, args, setup);
    plat_fs_unlink(ok ? ready : started);
    rt_log("update: %s", ok ? "Setup's update mode starts as the game closes; the game comes back when it is done"
                            : "Setup's update mode could not be started; the update stays ready");
    if (!ok) upg_restart_instead();
}

bool upg_last_failure(char *version, size_t vn, char *err, size_t en, int *exit_code) {
    if (upd_launcher()) return false;
    upg_dir_once();
    char path[UPG_PATH], have[32], v[40];
    snprintf(path, sizeof path, "%s/result.json", g_upg_dir);
    char tried[32];
    plat_mutex_lock(&g_upg_mu);
    snprintf(tried, sizeof tried, "%s", g_upg_tried);
    plat_mutex_unlock(&g_upg_mu);
    upg_have(have, sizeof have);
    UpdHelperResult r;
    bool answered = upd_helper_result(path, &r) && !strcmp(r.action, "apply-update");
    if (answered && r.ok) return false;   // the last update went through
    if (answered) {
        // the helper names the release it was taking the install to; one that stopped before it knew leaves "" (the
        // scan then knows which package it was started from)
        snprintf(v, sizeof v, "%s", r.to[0] ? r.to : tried);
        char *plus = strchr(v, '+');   // "0.2.1+c146dd572" shows as 0.2.1
        if (plus) *plus = 0;
        // only an install that did not bring a newer version; once that version is in (a later Setup run), nothing
        if (v[0] && upd_version_cmp(v, have) > 0) {
            snprintf(version, vn, "%s", v);
            if (en) snprintf(err, en, "%s", r.error);
            *exit_code = r.exit;
            return true;
        }
    }
    // a package tried with no failure of its own on record (its helper was refused, or ended without writing one)
    if (!tried[0] || upd_version_cmp(tried, have) <= 0) return false;
    snprintf(version, vn, "%s", tried);
    if (en) err[0] = 0;
    *exit_code = -1;
    return true;
}
