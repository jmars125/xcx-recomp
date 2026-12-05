// runtime/file_patch.c's file_patch_serve on its own, for tests/file_patch_test.py: file_patch_serve_check PROFILE
// PATCH_DIR. The test writes <PATCH_DIR>/k<N>.xpatch for keys k0..k299 (each made from the made-up game file "k<N>":
// GAME_N bytes of (N + i) & 255) and slow.xpatch for key "slow" (the game's copy of "slow" reads in SLOW_MS). Checks
// that a key is built and written once (300 keys, past what the first cache held), that two threads opening one key
// both get its path, that a key already served answers while another key is being built, that the next start serves
// the outputs without writing them again, that a damaged output is made again (also one of the right size), and that an
// output deleted while the game runs is made again at the next open. Then a key with folders (d/e/k, written under
// <profile>/file-patches/m/d/e/) and a patch whose result is empty (key "empty"), each written once across a restart.
// A failure that may pass (the archive not mounted yet) is not kept, one that lasts is, a success replaces a racing
// thread's failure, a build a rebuild overtook is not kept, and file_patch_forget makes each key be looked at again.
// Prints "ok <checks>" or a FAIL line per check that fails.
#include <stdarg.h>
#define plat_file_write_atomic counted_write   // file_patch.c's writes, counted
#include "../runtime/file_patch.c"
#undef plat_file_write_atomic
int plat_file_write_atomic(const char *path, const void *data, size_t n);

#define GAME_N 4096
#define SLOW_MS 400
#define KEYS 300

static int writes;
int counted_write(const char *path, const void *data, size_t n) {
    __atomic_add_fetch(&writes, 1, __ATOMIC_RELAXED);
    return plat_file_write_atomic(path, data, n);
}

static RtConfig config;
const RtConfig *rt_config(void) { return &config; }
void rt_log(const char *fmt, ...) { (void)fmt; }
void rt_mods_shutdown(void) {}   // the platform file's exit path

static int mounted = 1;   // 0: the archive reads nothing, as before the RomFS is mounted
static int slow_entered;  // reads of a slow key begun: by then its build has looked up what was served
uint8_t *rom_archive_file(const char *key, size_t *n) {
    if (!mounted) return NULL;
    int slow = !strncmp(key, "slow", 4);
    if (slow) __atomic_add_fetch(&slow_entered, 1, __ATOMIC_RELEASE);
    if (slow) plat_sleep_ms(SLOW_MS);
    int seed = slow ? 7 : atoi(key + 1);
    uint8_t *p = malloc(GAME_N);
    for (int i = 0; p && i < GAME_N; i++) p[i] = (uint8_t)(seed + i);
    *n = GAME_N;
    return p;
}

static int checks, failures;
static void verify(int yes, const char *what) {
    checks++;
    if (!yes) {
        failures++;
        printf("FAIL %s\n", what);
    }
}

static int ends_with(const char *s, const char *tail) {
    size_t a = strlen(s), b = strlen(tail);
    return a >= b && !strcmp(s + a - b, tail);
}

static char patch_dir[1024];

// Waits until n reads of a slow key have begun (instead of guessing with a sleep how soon a thread starts).
static void wait_slow(int n) {
    for (int i = 0; i < 5000 && __atomic_load_n(&slow_entered, __ATOMIC_ACQUIRE) < n; i++) plat_sleep_ms(1);
}

// Under lock: 0 when a failure is kept for key, 1 a success, -1 nothing.
static int kept_for(const char *key) {
    char host[1200], out[1200];
    snprintf(host, sizeof host, "%s/%s.xpatch", patch_dir, key);
    plat_mutex_lock(&lock);
    int k = served_answer(key, host, out, sizeof out);
    plat_mutex_unlock(&lock);
    return k;
}

static int serve(const char *key, char *out) {
    char host[1200];
    snprintf(host, sizeof host, "%s/%s.xpatch", patch_dir, key);
    return file_patch_serve(key, host, "m", 0, out, 1200);
}

// A new start: what was served is forgotten (the outputs stay on disk).
static void restart(void) {
    for (int i = 0; i < nserved; i++) {
        free(served[i].key);
        free(served[i].patch);
        free(served[i].path);
    }
    nserved = 0;
}

typedef struct { const char *key; char path[1200]; int ok; uint64_t ms; } Job;
static void job(void *arg) {
    Job *j = arg;
    uint64_t t = plat_now_ms();
    j->ok = serve(j->key, j->path);
    j->ms = plat_now_ms() - t;
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    config.profile = argv[1];
    snprintf(patch_dir, sizeof patch_dir, "%s", argv[2]);
    char out[1200], first[1200], key[16];

    // 300 keys: each built and written once, then served from what is known
    int all = 1;
    for (int i = 0; i < KEYS; i++) {
        snprintf(key, sizeof key, "k%d", i);
        all &= serve(key, out);
    }
    verify(all, "300 keys served");
    verify(writes == KEYS, "each of 300 keys written once");
    all = 1;
    for (int i = 0; i < KEYS; i++) {
        snprintf(key, sizeof key, "k%d", i);
        all &= serve(key, out);
    }
    verify(all && writes == KEYS, "300 keys served again without a write");

    // two threads opening the slow key at once both get its path; a key already served answers meanwhile
    Job a = {"slow"}, b = {"slow"}, c = {"k5"};
    PlatThread *ta = plat_thread_new(job, &a, "serve a"), *tb = plat_thread_new(job, &b, "serve b");
    wait_slow(1);
    job(&c);
    plat_thread_join(ta);
    plat_thread_join(tb);
    verify(a.ok && b.ok && !strcmp(a.path, b.path), "two threads on one key both get its path");
    verify(c.ok && c.ms < SLOW_MS / 2, "a served key answers while another key is being built");

    // the next start: served from the outputs on disk, without writing
    int before = writes;
    restart();
    all = serve("k0", first);
    for (int i = 1; i < KEYS; i++) {
        snprintf(key, sizeof key, "k%d", i);
        all &= serve(key, out);
    }
    verify(all && writes == before, "the next start serves the outputs without writing");

    // a damaged output is made again: the wrong size, and the right size with other bytes
    static uint8_t junk[GAME_N + 4];
    restart();
    verify(plat_file_write_atomic(first, junk, GAME_N), "output cut short for the test");
    verify(serve("k0", out) && writes == before + 1, "an output of the wrong size is made again");
    restart();
    verify(plat_file_write_atomic(first, junk, sizeof junk), "output overwritten for the test");
    verify(serve("k0", out) && writes == before + 2, "an output of the right size with other bytes is made again");

    // an output deleted while the game runs: made again at the next open, not served as a missing file
    plat_file_delete(first);
    verify(serve("k0", out) && writes == before + 3 && plat_fs_kind(first) == PLAT_FS_FILE,
           "an output deleted while the game runs is made again");
    uint64_t n = 0;
    uint8_t *got = plat_file_read(first, &n);
    int right = got && n == GAME_N + 4 && !memcmp(got, "mod!", 4) && got[4] == 0 &&
                got[GAME_N + 3] == (uint8_t)(GAME_N - 1);
    free(got);
    verify(right, "the output made again is the patched file");

    // a failure that may pass is tried again at the next open; one that lasts is kept; forgetting (a mod list rebuilt)
    // looks at each patch again
    mounted = 0;
    verify(!serve("k1", out), "nothing served before the archive is mounted");
    mounted = 1;
    verify(serve("k1", out), "served at the next open once it is");
    before = writes;
    file_patch_forget();
    verify(serve("k1", out) && writes == before && nserved == 1, "after forgetting, served again from its output");

    // a failure is kept: a patch that doesn't fit, one that can't be read, a result that can't be written
    verify(!serve("bad", out) && kept_for("bad") == 0, "a patch that doesn't fit is kept as a failure");
    verify(!serve("nopatch", out) && kept_for("nopatch") == 0, "a patch that can't be read is kept as a failure");
    char blocked[1200];
    snprintf(blocked, sizeof blocked, "%s/file-patches/m/blocked", config.profile);
    plat_file_mkdir_p(blocked);   // a folder where the result goes: the write is refused
    verify(!serve("blocked", out) && kept_for("blocked") == 0, "a result that can't be written is kept as a failure");

    // a success finishing after a racing thread's failure replaces it
    Job s2 = {"slow2"};
    int entered = __atomic_load_n(&slow_entered, __ATOMIC_ACQUIRE);
    PlatThread *t2 = plat_thread_new(job, &s2, "serve slow2");
    wait_slow(entered + 1);
    char host[1200];
    snprintf(host, sizeof host, "%s/slow2.xpatch", patch_dir);
    plat_mutex_lock(&lock);
    served_add("slow2", host, NULL);   // as a thread that failed first would leave it
    plat_mutex_unlock(&lock);
    plat_thread_join(t2);
    verify(s2.ok && serve("slow2", out) && !strcmp(out, s2.path), "a success replaces a racing thread's failure");

    // a mod map rebuilt while a file is built: built again from the current patch before anything is written
    Job s3 = {"slow3"};
    entered = __atomic_load_n(&slow_entered, __ATOMIC_ACQUIRE);
    int writes_before = writes;
    PlatThread *t3 = plat_thread_new(job, &s3, "serve slow3");
    wait_slow(entered + 1);
    file_patch_forget();
    plat_thread_join(t3);
    verify(s3.ok && kept_for("slow3") == 1 && writes == writes_before + 1 &&
           __atomic_load_n(&slow_entered, __ATOMIC_ACQUIRE) == entered + 2,
           "a build that a rebuild overtook is made again from the current patch, then kept");

    // a key with folders keeps them under the mod's folder; an empty result is served without a second write
    before = writes;
    verify(serve("d/e/k", out) && ends_with(out, "/file-patches/m/d/e/k") && plat_fs_kind(out) == PLAT_FS_FILE,
           "a key with folders is written under the mod's folder with them");
    verify(serve("empty", out) && plat_file_size(out) == 0, "an empty result is served");
    restart();
    verify(serve("d/e/k", out) && serve("empty", out) && writes == before + 2,
           "both written once, also across a restart");

    if (!failures) printf("ok %d\n", checks);
    return failures != 0;
}
