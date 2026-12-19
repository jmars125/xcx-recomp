// runtime/update_check.c on its own, for tests/update_check_test.py: the JSON reader, version compare, release
// filtering, skip, the critical marker, digests, the launcher refusal, due logic and the state file, against a
// release list we wrote by hand (tests/update_check/feed.json, shaped like the GitHub API's). argv[1] is that folder,
// argv[2] an empty scratch folder standing in for the game folder's update/. mod_fetch_answer is a stub that copies the feed;
// the other release lists the checks need are written into the scratch folder as they go.
// Prints "FAIL file:line: expr" per failed check and "ok <n> checks" at the end; exit 1 on any failure.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Allocation counting for the big-feed check: the reader's calls to malloc, calloc and realloc add up here.
// g_fail_realloc makes realloc fail (the state file's text running out of memory).
static size_t g_alloc_bytes;
static int g_fail_realloc;
static void *cnt_malloc(size_t n) { g_alloc_bytes += n; return malloc(n); }
static void *cnt_calloc(size_t n, size_t m) { g_alloc_bytes += n * m; return calloc(n, m); }
static void *cnt_realloc(void *p, size_t n) { g_alloc_bytes += n; return g_fail_realloc ? NULL : realloc(p, n); }
#define malloc cnt_malloc
#define calloc cnt_calloc
#define realloc cnt_realloc

#include "../runtime/update_check.c"

#undef malloc
#undef calloc
#undef realloc

#ifdef _WIN32
#define setenv(k, v, o) _putenv_s(k, v)
#define unsetenv(k) _putenv_s(k, "")
#endif

const char rt_port_version[] = "0.2.0+973c626";

// ---- stubs for what update_check.c reaches
static char cfg_check[16];
const char *cfg_value(const char *name) {
    if (!strcmp(name, "XCX_UPDATE_CHECK")) return cfg_check[0] ? cfg_check : "daily";
    return "";
}
// XCX_UPDATE_FEED is read from the environment (plat_getenv), as in the game; NULL or "" unsets it.
static void set_feed(const char *v) {
    if (v && *v) setenv("XCX_UPDATE_FEED", v, 1);
    else unsetenv("XCX_UPDATE_FEED");
}
static unsigned cfg_ver = 1;
unsigned cfg_version(void) { return cfg_ver; }
void rt_log(const char *fmt, ...) { (void)fmt; }
void rt_mods_shutdown(void) {}

// The stub plays GitHub: fetch_status answers (200 with the canned file), fetch_left is X-RateLimit-Remaining;
// fetch_fail: no answer at all, fetch_local: a failure on this computer, fetch_broken: a 200 that broke off.
static char fetch_src[1100], fetch_url[600];
static int fetch_calls;
static int fetch_fail, fetch_local, fetch_broken;
static int fetch_status = 200, fetch_left = -1;
const char *mod_fetch_answer(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx,
                             FetchAnswer *ans) {
    (void)max; (void)progress; (void)ctx;
    fetch_calls++;
    snprintf(fetch_url, sizeof fetch_url, "%s", url);
    *ans = (FetchAnswer){0, -1, false};
    if (fetch_local) { ans->local = true; return "the download could not be saved: its folder cannot be written"; }
    if (fetch_fail) return "the server could not be reached; check the internet connection";
    ans->ratelimit_left = fetch_left;
    ans->status = fetch_status;
    if (fetch_status != 200) return fetch_status == 404 ? "the file is no longer at its link" : "the server refused the download";
    if (fetch_broken) return "the download broke off";
    uint64_t n; uint8_t *d = plat_file_read(fetch_src, &n);
    if (!d) return "no canned file";
    plat_file_write(path, d, n);
    free(d);
    return NULL;
}

static int64_t fake_now = 1800000000;
static int64_t clock_fn(void) { return fake_now; }

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void wait_done(void) {
    for (int i = 0; i < 500; i++) {
        if (!upd_status().checking) break;
        plat_sleep_ms(10);
    }
    for (int i = 0; i < 500; i++) {   // and the state file is written
        plat_mutex_lock(&g_mu);
        bool busy = g_dirty || g_writer;
        plat_mutex_unlock(&g_mu);
        if (!busy) return;
        plat_sleep_ms(10);
    }
}

// A fresh session: the module forgets everything in memory (the state file stays).
static void wait_writer(void) {   // the state file's writer and reader threads have finished
    for (int i = 0; i < 500; i++) {
        plat_mutex_lock(&g_mu);
        bool busy = g_dirty || g_writer || g_loading;
        plat_mutex_unlock(&g_mu);
        if (!busy) return;
        plat_sleep_ms(10);
    }
}

static void new_session(void) {
    wait_writer();
    g_launcher = -1;
    plat_mutex_lock(&g_mu);
    list_free(&g_rel);
    g_inited = g_checking = g_failed = g_loaded = g_loading = false;
    g_checked_at = g_fail_at = g_attempt_at = g_saved_attempt = 0;
    g_fail_kind = UPD_FAIL_NONE;
    g_error[0] = g_skipped[0] = g_card[0] = 0;
    upd_installed_override = NULL;
    g_gen++;
    plat_mutex_unlock(&g_mu);
    upd_init();
}

static bool loaded_now(void) {
    plat_mutex_lock(&g_mu);
    bool l = g_loaded;
    plat_mutex_unlock(&g_mu);
    return l;
}
static bool wait_loaded(void) {   // the state file read by its own thread (the setting turned on in the session)
    for (int i = 0; i < 500 && !loaded_now(); i++) plat_sleep_ms(10);
    return loaded_now();
}

static void write_text(const char *path, const char *text) { plat_file_write(path, text, strlen(text)); }
static uint8_t *read_all(const char *path) {   // the file as a C string, NULL when missing
    uint64_t n = 0;
    uint8_t *d = plat_file_read(path, &n);
    if (!d) return NULL;
    uint8_t *z = realloc(d, (size_t)n + 1);
    if (!z) { free(d); return NULL; }
    z[n] = 0;
    return z;
}

// One release as the API gives it (no assets), for the lists written below.
static void rel_json(Buf *b, const char *tag, const char *body, bool first) {
    char t[512];
    snprintf(t, sizeof t, "%s{\"tag_name\":\"%s\",\"name\":\"%s\",\"draft\":false,\"prerelease\":false,"
             "\"published_at\":\"2026-12-01T00:00:00Z\",\"body\":\"%s\",\"assets\":[]}", first ? "" : ",", tag, tag, body);
    b_str(b, t);
}

// A check of the list at path through the test feed (a fresh session on state-test.json); the snapshot after it.
static UpdStatus check_list(const char *path) {
    set_feed(path);
    new_session();
    upd_check_now();
    wait_done();
    return upd_status();
}

static void test_versions(void) {
    CHECK(upd_version_cmp("0.2.0", "0.2.0") == 0);
    CHECK(upd_version_cmp("0.2.0+973c626", "0.2.0") == 0);
    CHECK(upd_version_cmp("v0.2.0", "0.2.0+abc") == 0);
    CHECK(upd_version_cmp("0.2.0-rc1", "0.2.0") == 0);
    CHECK(upd_version_cmp("0.2.1", "0.2.0") > 0);
    CHECK(upd_version_cmp("0.2.0", "0.10.0") < 0);          // numeric, not text
    CHECK(upd_version_cmp("0.10.0", "0.9.9") > 0);
    CHECK(upd_version_cmp("1.0", "0.99.99") > 0);
    CHECK(upd_version_cmp("0.2", "0.2.0") == 0);            // missing parts are 0
    CHECK(upd_version_cmp("0.2.0.1", "0.2.0") > 0);
    CHECK(upd_version_cmp("junk", "0.0.0") == 0);
    CHECK(tag_is_stable("v0.2.1") && tag_is_stable("0.2.1"));
    CHECK(!tag_is_stable("test-0.2.0-rc3") && !tag_is_stable("v0.2.1-rc1") && !tag_is_stable("v0.2.x") && !tag_is_stable(""));
}

static void test_json(void) {
    const char *t = "{\"a\": [1, 2.5, -3, true, false, null, \"x\\u00e9\\ud83d\\ude00\\n\"], \"b\": {\"c\": \"d\"}, \"e\": 18446744073709551615}";
    JNode *r = j_parse(t, strlen(t));
    CHECK(r && r->type == J_OBJ);
    const JNode *a = j_get(r, "a");
    CHECK(a && a->type == J_ARR && a->n == 7);
    CHECK(a->kids[0].is_uint && a->kids[0].u == 1);
    CHECK(a->kids[1].num == 2.5 && !a->kids[1].is_uint);
    CHECK(a->kids[2].num == -3);
    CHECK(a->kids[3].type == J_BOOL && a->kids[3].b && !a->kids[4].b);
    CHECK(a->kids[5].type == J_NULL);
    CHECK(!strcmp(a->kids[6].s, "x\xC3\xA9\xF0\x9F\x98\x80\n"));
    CHECK(!strcmp(j_str(j_get(r, "b"), "c"), "d"));
    CHECK(j_get(r, "e")->u == 18446744073709551615ull);
    CHECK(!j_get(r, "missing"));
    j_free(r);
    const char *bad[] = {"", "{", "[1,]", "{\"a\" 1}", "[1] x", "\"abc", "\"\\q\"", "\"\\ud83d\"", "tru", "{\"a\":}", "[1 2]"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) { JNode *x = j_parse(bad[i], strlen(bad[i])); CHECK(!x); j_free(x); }
    char deep[200];
    memset(deep, '[', 100); memset(deep + 100, ']', 100);
    CHECK(!j_parse(deep, 200));                              // deeper than 32
    CHECK(has_critical_marker("x <!-- xcx: critical --> y") && has_critical_marker("<!--xcx:critical-->"));
    CHECK(!has_critical_marker("<!-- xcx: other -->") && !has_critical_marker("critical") && !has_critical_marker(NULL));
    char hex[65];
    digest_hex("sha256:ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef0123456789", hex);
    CHECK(!strcmp(hex, "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789"));
    digest_hex("sha256:short", hex); CHECK(!hex[0]);
    digest_hex("md5:00", hex); CHECK(!hex[0]);
    digest_hex(NULL, hex); CHECK(!hex[0]);
}

static void test_filtering_and_fields(const char *dir) {
    char p[1100]; snprintf(p, sizeof p, "%s/feed.json", dir);
    uint64_t n; uint8_t *d = plat_file_read(p, &n);
    CHECK(d);
    if (!d) return;
    JNode *root = j_parse((const char *)d, (size_t)n);
    free(d);
    RelList l;
    CHECK(root && list_from_json(root, &l));
    j_free(root);
    // draft v0.9.0, pre-release v0.2.2 and test-0.2.0-rc3 are dropped; newest first
    CHECK(l.n == 4);
    if (l.n == 4) {
        CHECK(!strcmp(l.v[0].tag, "v0.3.0") && !strcmp(l.v[1].tag, "v0.2.1") && !strcmp(l.v[2].tag, "v0.2.0") && !strcmp(l.v[3].tag, "v0.1.9"));
        CHECK(!strcmp(l.v[0].version, "0.3.0") && !strcmp(l.v[0].name, "Version 0.3.0"));
        CHECK(!strcmp(l.v[0].published, "2026-12-20T10:00:00Z"));
        CHECK(l.v[0].critical && !l.v[1].critical);
        CHECK(l.v[0].notes && strstr(l.v[0].notes, "\xC3\xA9 \xF0\x9F\x98\x80") && strstr(l.v[0].notes, "\"quoted\" line\\path"));
        CHECK(l.v[2].notes == NULL);                          // an empty body
        CHECK(l.v[0].asset_count == 2);                       // the http asset is dropped
        CHECK(!strcmp(l.v[0].assets[0].name, "XCX-Setup-0.3.0-windows.zip") && l.v[0].assets[0].size == 123456789);
        CHECK(!strcmp(l.v[0].assets[0].sha256, "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789"));
        CHECK(!l.v[0].assets[1].sha256[0]);
        CHECK(l.v[1].asset_count == 1 && !l.v[1].assets[0].sha256[0]);   // md5 digests are not used
    }
    list_free(&l);
}

// The check thread is done (checking is false), without waiting for any writer thread: a failure's state file must
// already be on disk then.
static void wait_checking(void) {
    for (int i = 0; i < 500 && upd_status().checking; i++) plat_sleep_ms(10);
}
static bool file_has_now(const char *path, const char *needle) {
    uint8_t *d = read_all(path);
    bool has = d && strstr((char *)d, needle);
    free(d);
    return has;
}

static bool file_has(const char *path, const char *needle) {
    wait_writer();
    uint8_t *d = read_all(path);
    bool has = d && strstr((char *)d, needle);
    free(d);
    return has;
}

// The last check's outcome in the snapshot and the state file, the one-minute limit on Check now (an hour after
// GitHub's limit), a skipped release in the snapshot, and the test feed's stand-in answers.
static void test_outcomes(const char *feed, const char *scratch) {
    char real_state[1100], test_state[1100];
    path_of(real_state, sizeof real_state, "state.json");
    path_of(test_state, sizeof test_state, "state-test.json");
    wait_writer();
    plat_file_delete(real_state);
    plat_file_delete(test_state);
    set_feed(NULL);
    fetch_fail = fetch_local = fetch_broken = 0;
    fetch_status = 200;
    fetch_left = -1;
    snprintf(fetch_src, sizeof fetch_src, "%s", feed);

    // A good check: the outcome and its start are saved.
    new_session();
    fake_now += 2 * 86400;
    int c0 = fetch_calls;
    upd_title_screen(); wait_done();
    UpdStatus st = upd_status();
    CHECK(fetch_calls == c0 + 1 && st.state == UPD_AVAILABLE && !st.failed);
    CHECK(st.fail == UPD_FAIL_NONE && st.attempt_at == fake_now);
    CHECK(file_has(real_state, "\"last_result\":\"ok\""));
    char la[64];
    snprintf(la, sizeof la, "\"last_attempt\":%lld", (long long)fake_now);
    CHECK(file_has(real_state, la));

    // Check now: at most once a minute after the last check started; the snapshot carries the time.
    int c1 = fetch_calls;
    CHECK(!upd_check_now() && fetch_calls == c1);             // the check above just ran
    CHECK(upd_check_now_wait() == UPD_CHECK_NOW_GAP && upd_status().check_now_at == fake_now + UPD_CHECK_NOW_GAP);
    fake_now += 59;
    CHECK(upd_check_now_wait() == 1 && !upd_check_now());
    fake_now += 1;
    CHECK(upd_check_now_wait() == 0 && upd_check_now());
    wait_done();
    CHECK(fetch_calls == c1 + 1);
    // a title screen's check counts too
    fake_now += 86400 + 1;
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == c1 + 2 && !upd_check_now());
    // a clock set back: the minute is not stretched
    fake_now -= 3600;
    CHECK(upd_check_now_wait() == 0);
    fake_now += 3600;
    // off: no check, whatever the minute says
    snprintf(cfg_check, sizeof cfg_check, "off");
    cfg_ver++;
    fake_now += UPD_CHECK_NOW_GAP;
    CHECK(!upd_check_now() && fetch_calls == c1 + 2 && upd_status().state == UPD_OFF);
    cfg_check[0] = 0;
    cfg_ver++;

    // Each failure says why; the known list still decides the state; the outcome is saved and read back.
    struct { int fail, local, broken, status, left; UpdFail kind; const char *name; } cases[] = {
        {1, 0, 0, 200, -1, UPD_FAIL_OFFLINE, "offline"},
        {0, 1, 0, 200, -1, UPD_FAIL_LOCAL, "local"},
        {0, 0, 1, 200, -1, UPD_FAIL_BAD_LIST, "bad_list"},     // an answer that broke off
        {0, 0, 0, 403, 0, UPD_FAIL_RATE_LIMIT, "rate_limited"},
        {0, 0, 0, 429, -1, UPD_FAIL_RATE_LIMIT, "rate_limited"},
        {0, 0, 0, 403, 12, UPD_FAIL_GITHUB, "github"},         // a 403 with requests left is no rate limit
        {0, 0, 0, 500, -1, UPD_FAIL_GITHUB, "github"},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        fetch_fail = cases[i].fail;
        fetch_local = cases[i].local;
        fetch_broken = cases[i].broken;
        fetch_status = cases[i].status;
        fetch_left = cases[i].left;
        fake_now += UPD_RETRY;                                // past any hold the case before left
        CHECK(upd_check_now()); wait_checking();
        char want[64];
        snprintf(want, sizeof want, "\"last_result\":\"%s\"", cases[i].name);
        CHECK(file_has_now(real_state, want));               // written by the check thread before it was done
        wait_done();
        st = upd_status();
        CHECK(st.failed && st.fail == cases[i].kind && st.state == UPD_AVAILABLE && st.error[0]);
        // Check now waits the minute, or the hour after GitHub's limit
        bool rate = cases[i].kind == UPD_FAIL_RATE_LIMIT;
        CHECK(upd_check_now_wait() == (rate ? UPD_RETRY : UPD_CHECK_NOW_GAP));
        fake_now += UPD_CHECK_NOW_GAP;
        CHECK(rate ? upd_check_now_wait() == UPD_RETRY - UPD_CHECK_NOW_GAP && !upd_check_now() : upd_check_now_wait() == 0);
        wait_done();
        fake_now -= UPD_CHECK_NOW_GAP;
        int64_t attempt = fake_now;
        new_session();
        st = upd_status();
        CHECK(st.failed && st.fail == cases[i].kind && st.attempt_at == attempt && st.error[0]);
        if (rate) CHECK(upd_check_now_wait() == UPD_RETRY);  // the hour holds across a restart too
        fake_now += UPD_CHECK_NOW_GAP;
    }
    // after GitHub's limit the next start waits the hour; after other failures it checks at once
    fetch_fail = fetch_local = fetch_broken = 0;
    fetch_status = 200;
    fetch_left = -1;
    fake_now += 86400;                                        // due again
    c1 = fetch_calls;
    upd_title_screen(); wait_done();                          // the saved failure is "github": checks
    CHECK(fetch_calls == c1 + 1 && !upd_status().failed);
    CHECK(file_has(real_state, "\"last_result\":\"ok\"") && file_has(real_state, "\"last_error\":\"\""));
    fetch_status = 403;
    fetch_left = 0;
    fake_now += 86400;
    upd_title_screen(); wait_done();
    CHECK(upd_status().fail == UPD_FAIL_RATE_LIMIT);
    new_session();
    fetch_status = 200;
    fetch_left = -1;
    c1 = fetch_calls;
    fake_now += 600;
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == c1 && upd_status().fail == UPD_FAIL_RATE_LIMIT);   // GitHub's limit holds back
    fake_now += 3600;
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == c1 + 1 && !upd_status().failed);

    // A saved failure without a start time (an edited file) is not shown; an older state file without the outcome keys
    // reads as no failure and no attempt.
    {
        char t[512];
        snprintf(t, sizeof t, "{\"last_check\":0,\"last_attempt\":0,\"last_result\":\"offline\",\"releases\":[]}");
        write_text(real_state, t);
        new_session();
        st = upd_status();
        CHECK(!st.failed && st.attempt_at == 0 && st.state == UPD_IDLE);
        snprintf(t, sizeof t, "{\"last_check\":%lld,\"skipped\":\"\",\"card_shown\":\"\",\"releases\":[]}", (long long)fake_now);
        write_text(real_state, t);
        new_session();
        st = upd_status();
        CHECK(!st.failed && st.attempt_at == 0 && st.fail == UPD_FAIL_NONE && st.state == UPD_CURRENT);
    }

    // A newer release the player skipped: up to date, with that release named.
    new_session();
    fake_now += 86400;
    upd_title_screen(); wait_done();
    CHECK(upd_status().state == UPD_AVAILABLE && upd_status().skipped[0] == 0);
    upd_skip("v0.3.0");
    st = upd_status();
    CHECK(st.state == UPD_CURRENT && !strcmp(st.skipped, "0.3.0"));
    // with nothing newer (or a version without a number) no release is called skipped, whatever was skipped once
    upd_installed_override = "0.3.0";
    plat_mutex_lock(&g_mu); g_gen++; plat_mutex_unlock(&g_mu);
    st = upd_status();
    CHECK(st.state == UPD_CURRENT && st.skipped[0] == 0);
    upd_installed_override = "unknown";
    plat_mutex_lock(&g_mu); g_gen++; plat_mutex_unlock(&g_mu);
    CHECK(upd_status().skipped[0] == 0);
    upd_installed_override = NULL;
    plat_mutex_lock(&g_mu); g_gen++; plat_mutex_unlock(&g_mu);
    wait_writer();
    plat_file_delete(real_state);

    // The test feed's stand-in answers (a local file): offline and the limit fail as GitHub would, through the same rule.
    {
        set_feed(feed);
        new_session();
        fake_now += UPD_CHECK_NOW_GAP;
        upd_title_screen(); wait_done();
        CHECK(upd_status().state == UPD_AVAILABLE);
        setenv("XCX_UPDATE_FEED_ANSWER", "offline", 1);
        fake_now += UPD_CHECK_NOW_GAP;
        upd_title_screen(); wait_done();
        CHECK(upd_status().fail == UPD_FAIL_OFFLINE);
        setenv("XCX_UPDATE_FEED_ANSWER", "429", 1);
        fake_now += UPD_CHECK_NOW_GAP;
        upd_title_screen(); wait_done();
        CHECK(upd_status().fail == UPD_FAIL_RATE_LIMIT);
        setenv("XCX_UPDATE_FEED_ANSWER", "403", 1);
        fake_now += UPD_CHECK_NOW_GAP;
        upd_title_screen(); wait_done();
        CHECK(upd_status().fail == UPD_FAIL_RATE_LIMIT);
        setenv("XCX_UPDATE_FEED_ANSWER", "502", 1);
        fake_now += UPD_CHECK_NOW_GAP;
        upd_title_screen(); wait_done();
        CHECK(upd_status().fail == UPD_FAIL_GITHUB);
        setenv("XCX_UPDATE_FEED_ANSWER", "200", 1);           // the file is read, as a good answer brings it
        fake_now += UPD_CHECK_NOW_GAP;
        upd_title_screen(); wait_done();
        CHECK(!upd_status().failed && upd_status().state == UPD_AVAILABLE);
        unsetenv("XCX_UPDATE_FEED_ANSWER");
        set_feed(NULL);
        (void)scratch;
    }
}

int main(int argc, char **argv) {
    if (argc < 3) { printf("usage: update_check_check <feed folder> <scratch folder>\n"); return 2; }
    char feed[1100]; snprintf(feed, sizeof feed, "%s/feed.json", argv[1]);
    snprintf(g_dir, sizeof g_dir, "%s/update", argv[2]);
    upd_clock = clock_fn;
    unsetenv("RECOMPLAUNCHER");
    set_feed(NULL);

    test_versions();
    test_json();
    test_filtering_and_fields(argv[1]);

    // The launcher: no state, no thread, no network, no files.
    setenv("RECOMPLAUNCHER", "1", 1);
    g_launcher = -1;
    upd_init(); upd_title_screen(); upd_check_now(); upd_skip("v0.3.0");
    CHECK(upd_status().state == UPD_LAUNCHER);
    CHECK(fetch_calls == 0 && !plat_dir_exists(g_dir));
    unsetenv("RECOMPLAUNCHER");
    g_launcher = -1;

    // Setting off.
    snprintf(cfg_check, sizeof cfg_check, "off");
    cfg_ver++;
    upd_title_screen();
    CHECK(upd_status().state == UPD_OFF && fetch_calls == 0);
    snprintf(cfg_check, sizeof cfg_check, "Off");                 // the word in any case
    cfg_ver++;
    CHECK(upd_status().state == UPD_OFF);
    snprintf(cfg_check, sizeof cfg_check, "0");                   // any other word is Daily, as the docs say
    cfg_ver++;
    CHECK(upd_status().state != UPD_OFF);
    cfg_check[0] = 0;
    cfg_ver++;
    CHECK(upd_status().state != UPD_OFF);

    // Before any check: idle, nothing on disk.
    new_session();
    CHECK(upd_status().state == UPD_IDLE && upd_status().newer == NULL);

    // A check through the real feed address (the stub plays GitHub): daily due logic.
    snprintf(fetch_src, sizeof fetch_src, "%s", feed);
    upd_title_screen();
    wait_done();
    CHECK(fetch_calls == 1 && !strcmp(fetch_url, UPD_FEED_URL));
    UpdStatus st = upd_status();
    CHECK(st.state == UPD_AVAILABLE && st.count == 2 && st.checked_at == fake_now);
    if (st.count == 2) {
        CHECK(!strcmp(st.newer[0].tag, "v0.3.0") && !strcmp(st.newer[1].tag, "v0.2.1"));
        CHECK(st.newer[0].critical && st.newer[0].assets && st.newer[0].asset_count == 2);
        CHECK(st.newer[0].notes && strstr(st.newer[0].notes, "A thing"));
    }
    CHECK(plat_dir_exists(g_dir));
    {   // the temp download is gone, the state file is there
        char p[1100]; path_of(p, sizeof p, "feed.tmp"); CHECK(!plat_file_exists(p));
        path_of(p, sizeof p, "state.json"); CHECK(plat_file_exists(p));
    }
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == 1);                                  // not due again the same day
    fake_now += 3600 * 23;
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == 1);
    fake_now += 3600 * 2;
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == 2);                                  // over a day
    fake_now += UPD_CHECK_NOW_GAP;                            // Check now waits a minute after the last check
    upd_check_now(); wait_done();
    CHECK(fetch_calls == 3);                                  // asked: checks even though not due

    // A new session reads the state file: the answer is there without any network.
    new_session();
    st = upd_status();
    CHECK(st.state == UPD_AVAILABLE && st.count == 2 && fetch_calls == 3);
    CHECK(st.newer && st.newer[0].notes && strstr(st.newer[0].notes, "A thing") && st.newer[0].critical);
    CHECK(st.newer && !strcmp(st.newer[0].assets[0].sha256, "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789"));
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == 3);                                  // still the same day

    // Off costs nothing at start-up: upd_init leaves the state file unread. Turned on in the session, the file is read
    // by a thread of its own (upd_status runs on the render thread), and the saved answer shows once it is done.
    snprintf(cfg_check, sizeof cfg_check, "off");
    cfg_ver++;
    new_session();
    plat_mutex_lock(&g_mu);
    bool touched = g_loaded || g_loading || g_rel.n;
    plat_mutex_unlock(&g_mu);
    CHECK(!touched && upd_status().state == UPD_OFF);
    cfg_check[0] = 0;
    cfg_ver++;
    upd_status();
    CHECK(wait_loaded());
    st = upd_status();
    CHECK(st.state == UPD_AVAILABLE && st.count == 2 && fetch_calls == 3);

    // Skip: that release and older stay quiet, a newer one shows again; survives a restart.
    upd_skip("v0.2.1");
    CHECK(upd_is_skipped("v0.2.1") && upd_is_skipped("v0.2.0") && !upd_is_skipped("v0.3.0"));
    st = upd_status();
    CHECK(st.state == UPD_AVAILABLE && st.count == 2);        // 0.3.0 is not skipped
    upd_skip("v0.3.0");
    st = upd_status();
    CHECK(st.state == UPD_CURRENT && st.count == 0 && st.newer == NULL);
    upd_skip("v0.1.0");                                       // an older skip never lowers it
    CHECK(upd_is_skipped("v0.3.0"));
    new_session();
    CHECK(upd_is_skipped("v0.3.0") && upd_status().state == UPD_CURRENT);
    // a newer release than the skipped one shows again
    plat_mutex_lock(&g_mu); copy_str(g_skipped, sizeof g_skipped, "v0.2.5"); g_gen++; plat_mutex_unlock(&g_mu);
    CHECK(upd_status().state == UPD_AVAILABLE);
    plat_mutex_lock(&g_mu); g_skipped[0] = 0; g_gen++; g_dirty = true; plat_mutex_unlock(&g_mu); state_flush();

    // The title card: once per version, a newer tag is due again, kept in the state file.
    CHECK(upd_card_due("v0.3.0"));
    upd_card_shown("v0.3.0");
    CHECK(!upd_card_due("v0.3.0") && !upd_card_due("v0.2.1") && upd_card_due("v0.3.1"));
    new_session();
    CHECK(!upd_card_due("v0.3.0") && upd_card_due("v0.3.1"));

    // The test feed: a local file, checked at every title screen; the download is not used. Its state lives in
    // state-test.json: the player's state.json (here with the card for v0.3.0 shown) is neither read nor written.
    char real_state[1100], test_state[1100];
    path_of(real_state, sizeof real_state, "state.json");
    path_of(test_state, sizeof test_state, "state-test.json");
    uint8_t *real_before = read_all(real_state);
    CHECK(real_before && strstr((char *)real_before, "\"card_shown\":\"v0.3.0\""));
    set_feed(feed);
    new_session();
    CHECK(upd_card_due("v0.3.0"));                            // the real file's card is not read
    int before = fetch_calls;
    upd_title_screen(); wait_done();
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == before && upd_status().state == UPD_AVAILABLE);
    upd_card_shown("v0.3.0");
    upd_skip("v0.2.1");
    wait_writer();
    {   // two checks happened: the clock did not move, so only a feed override could have allowed the second
        uint8_t *d = read_all(test_state);
        CHECK(d && strstr((char *)d, "\"last_check\":") && strstr((char *)d, "v0.3.0") && !strstr((char *)d, "v0.9.0"));
        CHECK(d && strstr((char *)d, "\"skipped\":\"v0.2.1\""));
        free(d);
        uint8_t *after = read_all(real_state);
        CHECK(after && real_before && !strcmp((char *)after, (char *)real_before));
        free(after);
    }
    free(real_before);
    // an https feed override goes through mod_fetch with that URL
    set_feed("https://example.test/feed.json");
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == before + 1 && !strcmp(fetch_url, "https://example.test/feed.json"));
    set_feed(NULL);
    new_session();                                            // the player's state again
    CHECK(!upd_card_due("v0.3.0") && !upd_is_skipped("v0.2.1"));

    // Failures: the answer is FAILED with a reason, the last good list stays, and the title screen waits before it retries.
    fake_now += 3 * 86400;
    fetch_fail = 1;
    int c0 = fetch_calls;
    upd_title_screen(); wait_done();
    st = upd_status();
    CHECK(st.failed && st.error[0] && fetch_calls == c0 + 1 && st.fail == UPD_FAIL_OFFLINE);
    CHECK(st.state == UPD_AVAILABLE && st.count == 2);        // the known list still shows (offline plate)
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == c0 + 1);
    fake_now += 3601;
    fetch_fail = 0;
    upd_title_screen(); wait_done();
    CHECK(fetch_calls == c0 + 2 && upd_status().state == UPD_AVAILABLE && !upd_status().failed);

    // Garbage in the feed and in the state file.
    char junk[1100]; snprintf(junk, sizeof junk, "%s/junk.json", argv[2]);
    plat_file_write(junk, "{\"not\":\"a list\"}", 16);
    set_feed(junk);
    fake_now += UPD_CHECK_NOW_GAP;
    upd_check_now(); wait_done();
    CHECK(upd_status().failed && upd_status().fail == UPD_FAIL_BAD_LIST);
    set_feed(NULL);
    {
        char p[1100]; path_of(p, sizeof p, "state.json");
        wait_writer();
        plat_file_write(p, "{oops", 5);
        new_session();
        CHECK(upd_status().state == UPD_IDLE);
    }

    // A build without a version number ("unknown") cannot compare: no plate, whatever the list says.
    set_feed(feed);                                           // through the next part: its new session reads state-test.json
    new_session();
    upd_check_now(); wait_done();
    CHECK(upd_status().state == UPD_AVAILABLE);
    upd_installed_override = "unknown";
    plat_mutex_lock(&g_mu); g_gen++; plat_mutex_unlock(&g_mu);
    CHECK(upd_status().state == UPD_CURRENT && upd_status().count == 0);

    // A check running or failing does not hide what is already known: the saved list shows at once.
    new_session();
    st = upd_status();
    CHECK(st.state == UPD_AVAILABLE);
    plat_mutex_lock(&g_mu); g_checking = true; g_gen++; plat_mutex_unlock(&g_mu);
    st = upd_status();
    CHECK(st.checking && st.state == UPD_AVAILABLE && st.count == 2);
    plat_mutex_lock(&g_mu); g_checking = false; g_gen++; plat_mutex_unlock(&g_mu);
    set_feed(NULL);

    // The same answer comes from the cache until something changes.
    UpdStatus s1 = upd_status(), s2 = upd_status();
    CHECK(s1.newer == s2.newer && s1.state == s2.state);

    // Release lists of other shapes, each through the test feed.
    {
        char lp[1100];
        snprintf(lp, sizeof lp, "%s/list.json", argv[2]);
        wait_writer();
        plat_file_delete(test_state);                         // no skip left from the test feed's part above
        // empty: a good answer with nothing in it
        write_text(lp, "[]");
        st = check_list(lp);
        CHECK(!st.failed && st.state == UPD_CURRENT && st.count == 0 && !st.newer && !st.critical);
        // exactly one release newer than 0.2.0
        Buf b = {0};
        b_str(&b, "[");
        rel_json(&b, "v0.2.1", "One fix.", true);
        rel_json(&b, "v0.2.0", "", false);
        b_str(&b, "]");
        write_text(lp, b.p);
        free(b.p);
        st = check_list(lp);
        CHECK(st.state == UPD_AVAILABLE && st.count == 1 && st.newer && !strcmp(st.newer[0].tag, "v0.2.1") && !st.critical);
        uint32_t gen1 = st.list_gen;
        // the critical marker on an older newer release marks the whole update, and says which release it is
        b = (Buf){0};
        b_str(&b, "[");
        rel_json(&b, "v0.3.0", "Features.", true);
        rel_json(&b, "v0.2.1", "<!-- xcx: critical -->Save fix.", false);
        rel_json(&b, "v0.1.0", "<!-- xcx: critical -->Older than ours.", false);
        b_str(&b, "]");
        write_text(lp, b.p);
        free(b.p);
        st = check_list(lp);
        CHECK(st.state == UPD_AVAILABLE && st.count == 2 && !st.newer[0].critical);
        CHECK(st.critical == &st.newer[1] && !strcmp(st.critical->tag, "v0.2.1"));
        CHECK(st.list_gen != gen1);                           // a new list: the notes are laid out again
        // more than UPD_KEEP stable releases: the newest 30 are kept
        b = (Buf){0};
        b_str(&b, "[");
        for (int i = 0; i < 35; i++) { char t[24]; snprintf(t, sizeof t, "v1.%d.0", i); rel_json(&b, t, "", i == 0); }
        b_str(&b, "]");
        write_text(lp, b.p);
        free(b.p);
        st = check_list(lp);
        CHECK(st.state == UPD_AVAILABLE && st.count == UPD_KEEP);
        CHECK(st.count == UPD_KEEP && !strcmp(st.newer[0].tag, "v1.34.0") && !strcmp(st.newer[UPD_KEEP - 1].tag, "v1.5.0"));
        // a tag whose version would not fit UpdRelease.version is dropped (tag and version never disagree)
        b = (Buf){0};
        b_str(&b, "[");
        rel_json(&b, "v100000000.100000000.100000000.100", "", true);   // the version is 33 characters
        rel_json(&b, "v100000000.100000000.100000000.10", "", false);   // 32: one too many for the buffer
        rel_json(&b, "v100000000.100000000.100000000.1", "", false);    // 31: fits
        b_str(&b, "]");
        write_text(lp, b.p);
        free(b.p);
        st = check_list(lp);
        CHECK(st.count == 1 && !strcmp(st.newer[0].version, "100000000.100000000.100000000.1"));
        set_feed(NULL);
    }

    // A release title with control characters: one line (a line break would spill below the card).
    {
        const char *t = "{\"tag_name\":\"v0.4.0\",\"name\":\"Two\\nlines\\tand a tab\",\"body\":\"\","
                        "\"assets\":[{\"name\":\"a\",\"browser_download_url\":\"https://x.test/a\",\"size\":-5},"
                        "{\"name\":\"b\",\"browser_download_url\":\"https://x.test/b\",\"size\":1e300},"
                        "{\"name\":\"c\",\"browser_download_url\":\"https://x.test/c\",\"size\":18446744073709551615},"
                        "{\"name\":\"d\",\"browser_download_url\":\"https://x.test/d\",\"size\":2.0e3}]}";
        JNode *j = j_parse(t, strlen(t));
        UpdRelease r;
        CHECK(j && rel_from_json(j, &r));
        CHECK(!strcmp(r.name, "Two lines and a tab"));
        // sizes that are negative, not representable or past the state file's signed field count as unknown
        CHECK(r.asset_count == 4 && r.assets[0].size == 0 && r.assets[1].size == 0 && r.assets[2].size == 0);
        CHECK(r.asset_count == 4 && r.assets[3].size == 2000);
        rel_free(&r);
        j_free(j);
    }

    // Text cut to a buffer ends at a character boundary, never inside a UTF-8 sequence.
    {
        char out[8];
        copy_str(out, 4, "a\xC3\xA9\xC3\xA9");   // "aéé": 3 bytes fit, "aé" is whole
        CHECK(!strcmp(out, "a\xC3\xA9"));
        copy_str(out, 3, "a\xC3\xA9\xC3\xA9");   // 2 bytes fit: the é would be cut, so "a"
        CHECK(!strcmp(out, "a"));
        copy_str(out, 5, "\xF0\x9F\x98\x80x");   // the 4-byte emoji fits exactly
        CHECK(!strcmp(out, "\xF0\x9F\x98\x80"));
        copy_str(out, 4, "\xF0\x9F\x98\x80x");
        CHECK(!out[0]);
    }

    // Out of memory while the state file's text is built: no text, so no cut-off file is written.
    {
        plat_mutex_lock(&g_mu);
        g_fail_realloc = 1;
        size_t n = 0;
        char *t = state_serialize(&n);
        g_fail_realloc = 0;
        char *ok = state_serialize(&n);
        plat_mutex_unlock(&g_mu);
        CHECK(!t && ok && n > 0);
        free(t);
        free(ok);
    }

    // A damaged state file: a last_check that is not finite, negative or absurd counts as never (a check is due),
    // and a last_check whose list does not parse is not taken.
    {
        const char *rel = "[{\"tag_name\":\"v0.3.0\",\"name\":\"x\",\"body\":\"b\",\"assets\":[]}]";
        const char *times[] = {"1e999", "-5", "1e300", "253402300800"};
        for (size_t i = 0; i < sizeof times / sizeof *times; i++) {
            char t[256];
            snprintf(t, sizeof t, "{\"last_check\":%s,\"skipped\":\"\",\"card_shown\":\"\",\"releases\":%s}", times[i], rel);
            write_text(real_state, t);
            new_session();
            plat_mutex_lock(&g_mu);
            int64_t c = g_checked_at;
            int n = g_rel.n;
            plat_mutex_unlock(&g_mu);
            CHECK(c == 0 && n == 1);
        }
        char t[256];
        snprintf(t, sizeof t, "{\"last_check\":%lld,\"skipped\":\"\",\"card_shown\":\"\",\"releases\":\"no list\"}",
                 (long long)fake_now);
        write_text(real_state, t);
        new_session();
        plat_mutex_lock(&g_mu);
        int64_t c = g_checked_at;
        plat_mutex_unlock(&g_mu);
        CHECK(c == 0 && upd_status().state == UPD_IDLE);
        snprintf(t, sizeof t, "{\"last_check\":%lld,\"skipped\":\"\",\"card_shown\":\"\",\"releases\":%s}", (long long)fake_now, rel);
        write_text(real_state, t);
        new_session();
        CHECK(upd_status().state == UPD_AVAILABLE && upd_status().checked_at == fake_now);
    }

    // A real-size feed: 30 releases with long bodies and several assets each. The reader's allocations stay near the
    // size of the text (a buffer per string sized to the rest of the input would ask for gigabytes).
    {
        Buf big = {0};
        b_str(&big, "[");
        for (int i = 0; i < 30; i++) {
            char head[256];
            snprintf(head, sizeof head, "%s{\"tag_name\":\"v1.%d.0\",\"name\":\"Release %d\",\"draft\":false,\"prerelease\":false,"
                     "\"published_at\":\"2026-12-01T00:00:00Z\",\"body\":\"", i ? "," : "", i, i);
            b_str(&big, head);
            for (int k = 0; k < 400; k++) b_str(&big, "- A line of release notes with some words in it \\u00e9 and \\\"quotes\\\".\\n");
            b_str(&big, "\",\"assets\":[");
            for (int k = 0; k < 6; k++) {
                char as[400];
                snprintf(as, sizeof as, "%s{\"name\":\"asset-%d.zip\",\"size\":12345,\"browser_download_url\":\"https://example.test/a%d/%d.zip\","
                         "\"digest\":\"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\",\"uploader\":{\"login\":\"x\",\"id\":1}}",
                         k ? "," : "", k, i, k);
                b_str(&big, as);
            }
            b_str(&big, "]}");
        }
        b_str(&big, "]");
        g_alloc_bytes = 0;
        JNode *r = j_parse(big.p, big.n);
        size_t used = g_alloc_bytes;
        CHECK(r && r->type == J_ARR && r->n == 30);
        CHECK(used < big.n * 4);
        printf("big feed: %zu bytes of text, %zu bytes requested\n", big.n, used);
        RelList l;
        CHECK(list_from_json(r, &l) && l.n == 30 && l.v[0].asset_count == 6);
        list_free(&l);
        j_free(r);
        free(big.p);
    }

    test_outcomes(feed, argv[2]);

    if (fails) { printf("%d of %d checks failed\n", fails, checks); return 1; }
    printf("ok %d checks\n", checks);
    return 0;
}
