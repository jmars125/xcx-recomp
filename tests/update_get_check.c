// runtime/update_get.c on its own, for tests/update_get_test.py: the in-game update's download and switch as a state
// machine. Packages are local files (file:<path>, the test feed's way) or a stubbed mod_fetch_ex; argv[1] is a folder
// with the test's zips (made by the .py), argv[2] an empty scratch folder standing in for <game folder>.
// The download, the checksum, the unpack, cancel, offline, no room, a damaged package, a ready package found again at the
// next start, the old packages' cleanup, the helper's command line at quit, a failed install that must not run again,
// a dropped package, and result.json. Windows unpacks the zip; Linux only puts the AppImage in place, so the unpack's
// own checks run on Windows only.
// Prints "FAIL file:line: expr" per failed check and "ok <n> checks" at the end; exit 1 on any failure.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/update_check.c"

// the helper is never really started: its command line is recorded
static char started_exe[600], started_args[2400], started_cwd[600];
static int started;
static int test_start_detached(const char *exe, const char *const *args, const char *cwd);
// the free space the room check sees: -1 the real disk's
static int64_t g_test_free = -1;
static int64_t test_disk_free(const char *path) { return g_test_free >= 0 ? g_test_free : plat_disk_free(path); }
#define plat_start_detached test_start_detached
#define plat_disk_free test_disk_free
#include "../runtime/update_get.c"
#undef plat_start_detached
#undef plat_disk_free

#ifdef _WIN32
#define setenv(k, v, o) _putenv_s(k, v)
#define unsetenv(k) _putenv_s(k, "")
#endif

const char rt_port_version[] = "0.2.0+973c626";

// ---- stubs for what update_check.c and update_get.c reach
static const char *g_check_setting = "";   // XCX_UPDATE_CHECK as the player set it
const char *cfg_value(const char *name) { return !strcmp(name, "XCX_UPDATE_CHECK") ? g_check_setting : ""; }
unsigned cfg_version(void) { return 1; }
static int g_verbose;
void rt_log(const char *fmt, ...) {
    if (!g_verbose) return;
    va_list a;
    va_start(a, fmt);
    vprintf(fmt, a);
    va_end(a);
    printf("\n");
}
void rt_mods_shutdown(void) {}
static int restart_started;
int rt_restart_started(void) { return restart_started; }
int rt_restart_claim(void) { return restart_started ? 0 : (restart_started = 1); }
void rt_restart_release(void) { restart_started = 0; }
static int restarts;
int rt_restart_game(void) { restarts++; return 1; }

// mod_fetch (update_check.c's list) is not used here; mod_fetch_ex stands for a server: "https://offline/" cannot be
// reached, "https://refused/" answers 404, "https://copy/<path>" serves the local file at <path>.
const char *mod_fetch(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx) {
    (void)url; (void)path; (void)max; (void)progress; (void)ctx;
    return "not used";
}
const char *mod_fetch_ex(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx,
                         const volatile int *stop, int *unreachable) {
    (void)max; (void)stop;
    if (unreachable) *unreachable = 0;
    if (!strncmp(url, "https://offline/", 16)) {
        if (unreachable) *unreachable = 1;
        return "the server could not be reached; check the internet connection";
    }
    if (!strncmp(url, "https://refused/", 16)) return "the file is no longer at its link";
    if (!strncmp(url, "https://copy/", 13)) {
        uint64_t n;
        uint8_t *d = plat_file_read(url + 13, &n);
        if (!d) return "the download failed";
        plat_file_write(path, d, n);
        if (progress) progress(n, n, ctx);
        free(d);
        return NULL;
    }
    return "the download failed";
}

static int g_start_fails;   // the helper's start fails (as a missing or blocked program would)
static int test_start_detached(const char *exe, const char *const *args, const char *cwd) {
    if (g_start_fails) return 0;
    started++;
    snprintf(started_exe, sizeof started_exe, "%s", exe);
    snprintf(started_cwd, sizeof started_cwd, "%s", cwd ? cwd : "");
    started_args[0] = 0;
    for (const char *const *a = args; a && *a; a++) {
        strncat(started_args, *a, sizeof started_args - strlen(started_args) - 2);
        strncat(started_args, "|", sizeof started_args - strlen(started_args) - 1);
    }
    return 1;
}

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static char g_in[1024], g_game[1024];

static void sha_of(const char *path, char out[65]) {
    uint64_t n = 0;
    uint8_t *d = plat_file_read(path, &n);
    uint8_t h[32];
    sha256(d ? d : (const uint8_t *)"", d ? (size_t)n : 0, h);
    for (int i = 0; i < 32; i++) snprintf(out + 2 * i, 3, "%02x", h[i]);
    free(d);
}
static uint64_t size_of(const char *path) {
    uint64_t n = 0;
    uint8_t *d = plat_file_read(path, &n);
    free(d);
    return d ? n : 0;
}

// A release 0.2.1 with one asset: name, url, the digest of the file at digest_of (NULL: no digest) and its size.
static UpdAsset g_a;
static UpdRelease g_r;
static void release(const char *name, const char *url, const char *digest_of, uint64_t size) {
    memset(&g_a, 0, sizeof g_a);
    memset(&g_r, 0, sizeof g_r);
    snprintf(g_a.name, sizeof g_a.name, "%s", name);
    snprintf(g_a.url, sizeof g_a.url, "%s", url);
    if (digest_of) sha_of(digest_of, g_a.sha256);
    g_a.size = size;
    snprintf(g_r.tag, sizeof g_r.tag, "v0.2.1");
    snprintf(g_r.version, sizeof g_r.version, "0.2.1");
    g_r.asset_count = 1;
    g_r.assets = &g_a;
}

// Back to a fresh start of the game: update_get.c's state as at boot (the update folder is looked at again).
static void reboot(void) {
    for (int i = 0; i < 500; i++) {   // a cleanup thread from the last start ends first
        plat_mutex_lock(&g_upg_mu);
        bool busy = g_upg_running || g_upg_cleaners;
        plat_mutex_unlock(&g_upg_mu);
        if (!busy) break;
        plat_sleep_ms(10);
    }
    plat_mutex_lock(&g_upg_mu);
    memset(&g_upg_st, 0, sizeof g_upg_st);
    g_upg_tried[0] = 0;
    g_upg_restart_asked = false;
    g_upg_scanned = false;
    restart_started = 0;
    g_upg_stop = 0;
    plat_mutex_unlock(&g_upg_mu);
}

static UpgStatus wait_settled(void) {
    UpgStatus st = upg_status();
    for (int i = 0; i < 3000; i++) {
        plat_mutex_lock(&g_upg_mu);
        bool busy = g_upg_running || g_upg_cleaners;
        plat_mutex_unlock(&g_upg_mu);
        st = upg_status();
        if (!busy) break;
        plat_sleep_ms(10);
    }
    return st;
}

static bool exists(const char *rel) {
    char p[2048];
    snprintf(p, sizeof p, "%s/update/%s", g_game, rel);
    return plat_fs_kind(p) != PLAT_FS_MISSING;
}

static void in(char *out, size_t n, const char *file) { snprintf(out, n, "%s/%s", g_in, file); }

#ifdef _WIN32
#define ASSET "XCX-Setup-0.2.1-windows.zip"
#define OTHER_ASSET "XCX-Setup-0.2.1-x86_64.AppImage"
#define HELPER "python/python.exe"
#else
#define ASSET "XCX-Setup-0.2.1-x86_64.AppImage"
#define OTHER_ASSET "XCX-Setup-0.2.1-windows.zip"
#define HELPER "XCX-Setup.AppImage"
#endif

static void put(const char *rel, const char *text) {
    char p[2048];
    snprintf(p, sizeof p, "%s/update/%s", g_game, rel);
    char *slash = strrchr(p, '/');
    *slash = 0;
    plat_file_mkdir_p(p);
    *slash = '/';
    plat_file_write(p, text, strlen(text));
}

// A package left ready for version v by an earlier run (what the worker leaves).
static void ready_package(const char *v) {
    char rel[200];
    snprintf(rel, sizeof rel, "setup-%s/" HELPER, v);
    put(rel, "stand-in");
    snprintf(rel, sizeof rel, "setup-%s/" UPG_READY_FILE, v);
    put(rel, "{\"version\":\"x\",\"asset\":\"x\",\"sha256\":\"x\"}\n");
}

// result.json as installer/update.py writes it, after a short wait so its time is later than what came before.
static void helper_result(bool ok, const char *to, const char *error, int code) {
    plat_sleep_ms(30);
    char t[600];
    snprintf(t, sizeof t, "{\n \"ok\": %s,\n \"action\": \"apply-update\",\n \"from\": \"0.2.0\",\n \"to\": \"%s\",\n"
                          " \"error\": \"%s\",\n \"params\": {},\n \"intact\": true,\n \"exit\": %d,\n"
                          " \"finished\": \"x\"\n}\n", ok ? "true" : "false", to, error, code);
    put("result.json", t);
}

static void remove_result(void) {
    char p[2048];
    snprintf(p, sizeof p, "%s/update/result.json", g_game);
    plat_fs_unlink(p);
}

int main(int argc, char **argv) {
    if (argc < 3) { printf("usage: update_get_check <inputs> <game folder>\n"); return 2; }
    g_verbose = getenv("UPG_VERBOSE") != NULL;
    snprintf(g_in, sizeof g_in, "%s", argv[1]);
    snprintf(g_game, sizeof g_game, "%s", argv[2]);
    snprintf(g_upg_dir, sizeof g_upg_dir, "%s/update", g_game);   // update_get.c's folder (update_check.c's g_dir is its own)
    plat_file_mkdir_p(g_upg_dir);
    unsetenv("RECOMPLAUNCHER");
    char good[1100], bad[1100], big[1100], noexe[1100], url[1200];
    in(good, sizeof good, "good.zip");     // XCX-Setup/python/python.exe and two more files
    in(bad, sizeof bad, "notzip.zip");     // not a zip at all
    in(big, sizeof big, "big.zip");        // 4 MB, for the stop
    in(noexe, sizeof noexe, "noexe.zip");  // a zip without python/python.exe

    // ---- which asset, and whether the button is offered
    release(ASSET, "https://copy/x", good, 10);
    CHECK(upg_asset(&g_r) == &g_a);
    CHECK(upg_offered(&g_r));
    g_a.sha256[0] = 0;   // no digest: nothing to check it by
    CHECK(!upg_asset(&g_r) && !upg_offered(&g_r));
    release(OTHER_ASSET, "https://copy/x", good, 10);
    CHECK(!upg_asset(&g_r));   // not this system's
    release(ASSET, "https://copy/x", good, UPG_MAX_ASSET + 1);
    CHECK(!upg_asset(&g_r));   // listed bigger than any package can be
    release("../" ASSET, "https://copy/x", good, 10);
    CHECK(!upg_asset(&g_r));   // a name that is a path
    release("sub\\" ASSET, "https://copy/x", good, 10);
    CHECK(!upg_asset(&g_r));
    release(ASSET, "https://copy/x", good, 10);
    setenv("RECOMPLAUNCHER", "1", 1);
    __atomic_store_n(&g_launcher, -1, __ATOMIC_RELEASE);
    CHECK(!upg_offered(&g_r));
    CHECK(!upg_start(&g_r));
    unsetenv("RECOMPLAUNCHER");
    __atomic_store_n(&g_launcher, -1, __ATOMIC_RELEASE);
    CHECK(upg_status().state == UPG_IDLE);

    // ---- offline: nothing changes, a clear state
    release(ASSET, "https://offline/" ASSET, good, size_of(good));
    CHECK(upg_start(&g_r));
    UpgStatus st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_OFFLINE);
    CHECK(!exists("setup-0.2.1") && !exists("setup-0.2.1.part") && !exists("download"));

    // ---- the server refuses: a download error
    release(ASSET, "https://refused/x", good, size_of(good));
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_DOWNLOAD);

    // ---- a wrong checksum: the file goes, nothing is unpacked
    snprintf(url, sizeof url, "file:%s", good);
    release(ASSET, url, bad, size_of(good));   // the digest of another file
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_CHECKSUM);
    CHECK(!exists("setup-0.2.1") && !exists("setup-0.2.1.part") && !exists("download"));
    // the size the release lists is wrong: the same
    release(ASSET, url, good, size_of(good) + 1);
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_CHECKSUM);

    // ---- no room on the disk: refused before anything is written
    release(ASSET, url, good, size_of(good));
    g_test_free = 1000;
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_DISK && st.need > UPG_BUILD_ROOM);
    CHECK(!exists("download"));
    g_test_free = -1;

#ifdef _WIN32
    // ---- a package that is not a zip, and one without Setup's python
    snprintf(url, sizeof url, "file:%s", bad);
    release(ASSET, url, bad, size_of(bad));
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_DAMAGED);
    CHECK(!exists("setup-0.2.1.part") && !exists("setup-0.2.1"));
    snprintf(url, sizeof url, "file:%s", noexe);
    release(ASSET, url, noexe, size_of(noexe));
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_DAMAGED);
    CHECK(!exists("setup-0.2.1.part") && !exists("setup-0.2.1"));
#else
    (void)noexe;
#endif

    // ---- cancel while it downloads: back to idle, nothing left
    setenv("XCX_UPDATE_TEST_SLOW_MS", "40", 1);   // 64 steps of 64 KB, 40 ms each
    snprintf(url, sizeof url, "file:%s", big);
    release(ASSET, url, big, size_of(big));
    CHECK(upg_start(&g_r));
    CHECK(!upg_start(&g_r));   // one at a time
    plat_sleep_ms(300);
    st = upg_status();
    CHECK(st.state == UPG_DOWNLOADING && st.done > 0 && st.done < st.total && st.total == size_of(big));
    upg_cancel();
    st = wait_settled();
    CHECK(st.state == UPG_IDLE && st.error == UPG_ERR_CANCELLED);
    CHECK(!exists("download") && !exists("setup-0.2.1"));
    unsetenv("XCX_UPDATE_TEST_SLOW_MS");

    // ---- the whole way: download, check, unpack (the top folder dropped), ready
    snprintf(url, sizeof url, "file:%s", good);
    release(ASSET, url, good, size_of(good));
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_READY && st.error == UPG_ERR_NONE && !strcmp(st.version, "0.2.1"));
    CHECK(!strcmp(st.sha256, g_a.sha256));
    CHECK(exists("setup-0.2.1/" HELPER) && exists("setup-0.2.1/" UPG_READY_FILE));
#ifdef _WIN32
    CHECK(exists("setup-0.2.1/installer/update.py") && !exists("setup-0.2.1/XCX-Setup"));
#endif
    CHECK(!exists("download") && !exists("setup-0.2.1.part"));
    CHECK(!upg_start(&g_r));   // ready already
    CHECK(upg_restart_now());

    // ---- at quit: Setup's update mode, waiting for this process, relaunching
    restart_started = 1;   // F1's Restart started a copy: no helper
    upg_at_quit();
    CHECK(started == 0);
    restart_started = 0;
    g_check_setting = "off";   // the window (and Don't install) can't be reached: nothing installs
    upg_at_quit();
    CHECK(started == 0 && restart_started == 0);
    g_check_setting = "";
    setenv("RECOMPLAUNCHER", "1", 1);   // never under the launcher
    __atomic_store_n(&g_launcher, -1, __ATOMIC_RELEASE);
    upg_at_quit();
    CHECK(started == 0);
    unsetenv("RECOMPLAUNCHER");
    __atomic_store_n(&g_launcher, -1, __ATOMIC_RELEASE);
    upg_at_quit();
    CHECK(started == 1);
    CHECK(restart_started == 1);   // F1's Restart can't start a copy now
    CHECK(strstr(started_exe, "update/setup-0.2.1/" HELPER) != NULL);
    char want[2400];
#ifdef _WIN32
    const char *extract = "";
#else
    const char *extract = upg_fuse_usable() ? "" : "--appimage-extract-and-run|";
#endif
    snprintf(want, sizeof want, "%s-m|installer|--apply-update|--dest|%s|--wait-pid|%u|--relaunch|", extract, g_game,
             plat_process_id());
    CHECK(!strcmp(started_args, want));
    if (strcmp(started_args, want)) printf("  args %s\n  want %s\n", started_args, want);
    CHECK(strstr(started_cwd, "update/setup-0.2.1") != NULL);
    CHECK(exists("setup-0.2.1/" UPG_STARTED_FILE) && !exists("setup-0.2.1/" UPG_READY_FILE));

    // ---- the helper still runs (no result.json yet) when the game starts again: not ready, nothing removed
    reboot();
    st = upg_status();
    CHECK(st.state == UPG_IDLE);
    wait_settled();
    CHECK(exists("setup-0.2.1/" HELPER));
    started = 0;
    upg_at_quit();
    CHECK(started == 0);

    // ---- the install failed (it needs the game files): the package goes, the window says why, no quit retries it
    helper_result(false, "0.2.1", "update.needs_game_files", 3);
    reboot();
    st = upg_status();
    CHECK(st.state == UPG_IDLE);
    wait_settled();
    CHECK(!exists("setup-0.2.1"));
    char rv[32], re[64];
    int rc = 0;
    CHECK(upg_last_failure(rv, sizeof rv, re, sizeof re, &rc) && !strcmp(rv, "0.2.1") && rc == 3 &&
          !strcmp(re, "update.needs_game_files"));
    upg_at_quit();
    CHECK(started == 0);
    // one that stopped before it read the package names no version: the package it was started from does
    remove_result();
    reboot();
    ready_package("0.2.1");
    plat_sleep_ms(30);
    upg_at_quit();
    CHECK(started == 1);
    helper_result(false, "", "update.game_running", 2);
    reboot();
    CHECK(upg_status().state == UPG_IDLE);
    CHECK(upg_last_failure(rv, sizeof rv, re, sizeof re, &rc) && !strcmp(rv, "0.2.1") && rc == 2);
    wait_settled();
    CHECK(!exists("setup-0.2.1"));
    // the version is installed now (a later Setup run by hand): nothing to say
    g_upg_installed_test = "0.2.1";
    CHECK(!upg_last_failure(rv, sizeof rv, re, sizeof re, &rc));
    g_upg_installed_test = NULL;
    helper_result(true, "0.2.1+abc", "", 0);
    CHECK(!upg_last_failure(rv, sizeof rv, re, sizeof re, &rc));
    remove_result();
    reboot();   // a start with nothing tried and no result: nothing to say
    upg_status();
    CHECK(!upg_last_failure(rv, sizeof rv, re, sizeof re, &rc));

    // ---- the next start finds a ready package again; older ready ones, old and unfinished ones go
    started = 0;
    ready_package("0.2.1");
    ready_package("0.2.2");
    ready_package("0.2.0");                     // a version this game has
    put("setup-0.1.9/python/x", "x");           // an old package
    put("setup-0.2.3.part/x", "x");             // an unpack that never finished, or a drop
    put("setup-0.2.4/x", "x");                  // neither ready nor started
    put("download/x.part", "x");
    reboot();
    st = upg_status();
    CHECK(st.state == UPG_READY && !strcmp(st.version, "0.2.2"));
    wait_settled();
    CHECK(!exists("setup-0.2.1") && !exists("setup-0.2.0") && !exists("setup-0.1.9") && !exists("setup-0.2.3.part") &&
          !exists("setup-0.2.4") && !exists("download"));
    CHECK(exists("setup-0.2.2/" HELPER));
    // Update for another release replaces the ready one
    release(ASSET, url, good, size_of(good));
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_READY && !strcmp(st.version, "0.2.1") && !exists("setup-0.2.2"));
    // the same version published again with another file: Update is taken, and replaces it
    CHECK(!upg_start(&g_r));
    plat_mutex_lock(&g_upg_mu);
    snprintf(g_upg_st.sha256, sizeof g_upg_st.sha256, "%064d", 0);   // as a mark from the first upload
    plat_mutex_unlock(&g_upg_mu);
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_READY && !strcmp(st.sha256, g_a.sha256) && exists("setup-0.2.1/" HELPER));
    // the installed version is that one now (the update went through): nothing to do, the package goes
    g_upg_installed_test = "0.2.1";
    reboot();
    st = upg_status();
    CHECK(st.state == UPG_IDLE);
    upg_at_quit();
    CHECK(started == 0);
    wait_settled();
    CHECK(!exists("setup-0.2.1"));
    g_upg_installed_test = NULL;

    // ---- a start mark with no answer for longer than any helper runs: tried, and the window says so
    ready_package("0.2.1");
    put("setup-0.2.1/" UPG_STARTED_FILE, "{\"started_s\":1000}\n");   // 1970, beside a ready mark: the start counts
    reboot();
    CHECK(upg_status().state == UPG_IDLE);
    CHECK(upg_last_failure(rv, sizeof rv, re, sizeof re, &rc) && !strcmp(rv, "0.2.1") && rc == -1 && !re[0]);
    wait_settled();
    CHECK(!exists("setup-0.2.1"));

    // ---- Restart and update, and the helper can't start: the game starts again instead of staying closed
    ready_package("0.2.1");
    reboot();
    CHECK(upg_restart_now());
    g_start_fails = 1;
    restarts = 0;
    upg_at_quit();
    CHECK(started == 0 && restarts == 1 && restart_started == 0);
    CHECK(exists("setup-0.2.1/" UPG_READY_FILE) && !exists("setup-0.2.1/" UPG_STARTED_FILE));   // still ready
    g_start_fails = 0;
    reboot();   // a quit that was not Restart and update: no restart
    CHECK(upg_status().state == UPG_READY);
    g_start_fails = 1;
    upg_at_quit();
    CHECK(restarts == 1);
    g_start_fails = 0;
    upg_cancel();
    wait_settled();

    // ---- a ready package the player drops: out of use at once (a quit right after can't bring it back), then gone
    reboot();
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_READY);
    upg_cancel();
    CHECK(!exists("setup-0.2.1"));
    st = wait_settled();
    CHECK(st.state == UPG_IDLE && !exists("setup-0.2.1.part"));
    upg_at_quit();
    CHECK(started == 0);
    reboot();
    CHECK(upg_status().state == UPG_IDLE);

    // ---- a ready package that lost its program: Restart and update does not close the game
    ready_package("0.2.1");
    char p[2048];
    snprintf(p, sizeof p, "%s/update/setup-0.2.1/" HELPER, g_game);
    reboot();
    CHECK(upg_status().state == UPG_READY);
    plat_fs_unlink(p);
    CHECK(!upg_restart_now());
    st = wait_settled();
    CHECK(st.state == UPG_FAILED && st.error == UPG_ERR_DAMAGED && !exists("setup-0.2.1"));

    // ---- through the network path (mod_fetch_ex)
    reboot();
    snprintf(url, sizeof url, "https://copy/%s", good);
    release(ASSET, url, good, size_of(good));
    CHECK(upg_start(&g_r));
    st = wait_settled();
    CHECK(st.state == UPG_READY && exists("setup-0.2.1/" HELPER));

    printf("%s %d checks\n", fails ? "FAILED" : "ok", checks);
    return fails ? 1 : 0;
}
