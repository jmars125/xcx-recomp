// The archives a player may install from (runtime/mod_file_list.c) in made-up folders, for tests/mod_file_list_test.py: <mods>,
// then one command a line on stdin. A file that starts "PK" and holds "listed" is the library's; one that holds "slow" is read
// until it is dropped, "tables" has data tables that are looked at until it is dropped or "tables wait" lets the look end,
// "several" has two versions, "bad" can't be read.
// The list's clock is the test's: it stands still except where a command moves it, so a busy machine changes nothing. What a
// command waits for is a condition; one that doesn't come in WAIT_S ends the program with what it waited for.
#include <stdio.h>
#include <stdlib.h>
#include "../runtime/platform/platform.h"

static uint64_t the_clock = 1000000;
static uint64_t clock_now(void) { return __atomic_load_n(&the_clock, __ATOMIC_ACQUIRE); }
#define WAIT_S 30
static int begun, looked;   // looks at the folders begun (mod_found_folder is asked first), and the last one that is over
static int waits, by_itself;   // the worker's waits begun; by_itself: they end when their time is over, else only when it is woken
static int look_over(PlatCond *c, PlatMutex *m, uint32_t ms) {   // the worker's wait between two looks, under the list's lock
    if (ms > 3500) {   // the answer to the command that waits for the next look
        printf("waited too long: the worker asks for %u ms between two looks\n", (unsigned)ms);
        fflush(stdout);
        _Exit(3);
    }
    __atomic_store_n(&looked, __atomic_load_n(&begun, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
    __atomic_add_fetch(&waits, 1, __ATOMIC_RELEASE);
    return plat_cond_wait_ms(c, m, by_itself ? ms : 10 * WAIT_S * 1000);
}
static int threads;   // running ones
typedef struct { PlatThreadFn fn; void *arg; } Thread;
static void counted(void *arg) {
    const Thread t = *(Thread *)arg;
    free(arg);
    t.fn(t.arg);
    __atomic_sub_fetch(&threads, 1, __ATOMIC_ACQ_REL);
}
static int spawn(PlatThreadFn fn, void *arg, const char *name, size_t stack) {
    Thread *t = malloc(sizeof *t);
    *t = (Thread){fn, arg};
    __atomic_add_fetch(&threads, 1, __ATOMIC_ACQ_REL);
    return plat_thread_spawn(counted, t, name, stack);
}
#define plat_now_ms() clock_now()
#define plat_cond_wait_ms(c, m, ms) look_over(c, m, ms)
#define plat_thread_spawn(fn, arg, name, stack) spawn(fn, arg, name, stack)
#include "../runtime/mod_file_list.c"
#undef plat_now_ms
#undef plat_cond_wait_ms
#undef plat_thread_spawn

#define WAIT_FOR(cond, what)                                                \
    do {                                                                    \
        const uint64_t until_ = plat_now_ms() + WAIT_S * 1000;              \
        while (!(cond)) {                                                   \
            if (plat_now_ms() > until_) gave_up(what);                      \
            plat_sleep_ms(1);                                               \
        }                                                                   \
    } while (0)
static void gave_up(const char *what) {
    printf("waited %d s for %s\n", WAIT_S, what);   // the command's answer
    fflush(stdout);
    _Exit(3);
}

static const char *mods;
static int known, freed, stopped, tables_go, at_tables;   // at_tables: a look at a file's tables that hasn't ended
void rt_log(const char *fmt, ...) { (void)fmt; }
void rt_mods_shutdown(void) {}
const char *romfs_mods_dir(void) { return mods; }
static char down[1000];
int mod_found_folder(char *out, size_t cap) {
    __atomic_add_fetch(&begun, 1, __ATOMIC_ACQ_REL);
    return snprintf(out, cap, "%s", down) && down[0];
}
const char *mod_file_error_text(const ModFileError *e) { (void)e; return "why"; }

static int holds(const char *path, const char *what) {
    uint64_t n;
    char *data = (char *)plat_file_read(path, &n);
    int yes = 0;
    for (uint64_t i = 0; data && !yes && i + strlen(what) <= n; i++) yes = !memcmp(data + i, what, strlen(what));
    free(data);
    return yes;
}
int mod_file_know(ModFile *f, const char *path, ModArchiveTick tick, void *ctx) {
    (void)tick, (void)ctx;
    memset(f, 0, sizeof *f);
    plat_mutex_lock(&read_lock), known++, plat_mutex_unlock(&read_lock);
    PlatFile *open = plat_file_open_shared(path);
    if (!open) return 0;
    plat_file_close(open);
    snprintf(f->path, sizeof f->path, "%s", path);
    if (holds(path, "listed")) strcpy(f->sha256, "x"), strcpy(f->row.id, "the-mod"), strcpy(f->row.name, "The Mod");
    return 1;
}
int mod_file_read(ModFile *f, const char *top, ModArchiveTick tick, void *ctx, ModFileError *err) {
    memset(err, 0, sizeof *err);
    while (holds(f->path, "slow"))
        if (!tick(0, ctx)) return err->archive = MOD_AR_CANCELED, 0;
        else plat_sleep_ms(5);
    if (holds(f->path, "bad")) return err->archive = MOD_AR_DAMAGED, 0;
    if (holds(f->path, "several") && !top) {
        f->layout.choices = calloc(2, sizeof *f->layout.choices), f->layout.nchoices = 2;
        f->layout.choices[0] = strdup("pack/red"), f->layout.choices[1] = strdup("pack/blue");
        return err->layout = MOD_LAYOUT_SEVERAL, 0;
    }
    snprintf(f->layout.top, sizeof f->layout.top, "%s", top ? top : "");
    f->picked = top != NULL, f->read = 1, f->layout.count[0] = 7;
    return 1;
}
void mod_file_twins(ModFile *f, ModArchiveTick tick, void *ctx) { (void)f, (void)tick, (void)ctx; }
void mod_oldver_file(const ModFile *f, ModOldver *out, int (*tick)(uint64_t done, void *ctx), void *ctx) {
    memset(out, 0, sizeof *out);
    if (holds(f->path, "tables")) {
        __atomic_store_n(&at_tables, 1, __ATOMIC_RELEASE);
        while (!__atomic_load_n(&tables_go, __ATOMIC_ACQUIRE)) {
            if (!tick(0, ctx)) {
                __atomic_store_n(&at_tables, 0, __ATOMIC_RELEASE);
                __atomic_add_fetch(&stopped, 1, __ATOMIC_RELEASE);
                return;
            }
            if (f->layout.count[0] != 7) abort();   // freed under it
            plat_sleep_ms(1);
        }
        __atomic_store_n(&at_tables, 0, __ATOMIC_RELEASE);
    }
    out->rows = 7;
}
void mod_file_free(ModFile *f) {
    for (int i = 0; i < f->layout.nchoices; i++) free(f->layout.choices[i]);
    free(f->layout.choices);
    memset(&f->layout, 0, sizeof f->layout);
    f->read = 0, __atomic_add_fetch(&freed, 1, __ATOMIC_RELEASE);
}
void mod_file_forget(ModFile *f) { f->read = 0; }

// Whether the worker's waits end by themselves, from the one it is in now on.
static void set_by_itself(int on) {
    plat_mutex_lock(&lock);
    const int w = __atomic_load_n(&waits, __ATOMIC_ACQUIRE);
    by_itself = on;
    plat_cond_signal(&wake);
    plat_mutex_unlock(&lock);
    WAIT_FOR(__atomic_load_n(&waits, __ATOMIC_ACQUIRE) > w, "the worker to wait again");
}

static void says(void) {
    static const char *const names[] = {"none", "reading", "read", "several", "failed"};
    const ModFile *f;
    ModFileError e;
    int s;
    int late = 0;   // the file is read and its tables take long: the time it waits for them passes, once
    WAIT_FOR((!late && __atomic_load_n(&at_tables, __ATOMIC_ACQUIRE) &&
              (late = 1, __atomic_add_fetch(&the_clock, 1000, __ATOMIC_ACQ_REL)),
              (s = mod_file_list_reading(&f, &e)) != MOD_FILE_READING), "the file to be read");
    printf("%s", names[s]);
    if (s == MOD_FILE_READ) printf(" top %s", f->layout.top);
    if (s == MOD_FILE_READ_SEVERAL) printf(" %s %s", f->layout.choices[0], f->layout.choices[1]);
    if (s == MOD_FILE_READ_FAILED) printf(" %d", e.archive == MOD_AR_OPEN ? 1 : 2);
    puts("");
}

int main(int argc, char **argv) {
    char line[1200];
    if (argc < 2) return 2;
    mods = argv[1];
    const ModFileItem *it;
    int asked_at = -1;   // the looks begun when "again" was asked for
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "downloads ", 10)) snprintf(down, sizeof down, "%s", line + 10);
        else if (!strncmp(line, "show", 4)) {   // the list after a whole look from now on, as the page that stays open has it
            const int first = !started, before = asked_at >= 0 ? asked_at : __atomic_load_n(&begun, __ATOMIC_ACQUIRE);
            const int itself = !strcmp(line, "show by itself");
            if (itself) set_by_itself(1);
            mod_file_list_show();
            if (!first && asked_at < 0) {   // 3.5 s go by, and the page says all along that it is open
                for (int i = 0; i < 5; i++) __atomic_add_fetch(&the_clock, 700, __ATOMIC_ACQ_REL), mod_file_list_show();
                plat_mutex_lock(&lock);
                if (!itself) plat_cond_signal(&wake);   // in place of the end of its wait
                plat_mutex_unlock(&lock);
            }
            asked_at = -1;
            WAIT_FOR(__atomic_load_n(&looked, __ATOMIC_ACQUIRE) > before, "a look at the folders");
            if (itself) set_by_itself(0);
            const int n = mod_file_list(&it);
            printf("%d", n);
            for (int i = 0; i < n; i++) printf(" [%s%s %d%s%s]", it[i].in_mods ? "mods:" : "", it[i].name, it[i].is, it[i].listed ? " " : "", it[i].row.id);
            puts("");
        } else if (!strcmp(line, "again")) asked_at = __atomic_load_n(&begun, __ATOMIC_ACQUIRE), mod_file_list_again();
        else if (!strcmp(line, "failed") || !strcmp(line, "bad")) {   // the first of the list
            const int n = mod_file_list(&it);
            if (line[0] == 'f' && n > 0) mod_file_list_failed(it);
            printf("%d\n", n > 0 && mod_file_list_has_failed(it));
        }
        else if (!strcmp(line, "known")) plat_mutex_lock(&read_lock), printf("%d\n", known), plat_mutex_unlock(&read_lock);
        else if (!strcmp(line, "ends")) {   // once no reader runs: the files freed, the looks stopped
            WAIT_FOR(__atomic_load_n(&threads, __ATOMIC_ACQUIRE) == !!started, "the readers to end");   // the list's worker never does
            printf("%d freed, %d stopped\n", freed, stopped);
        } else if (!strncmp(line, "tables", 6)) {
            ModOldver o;
            if (!strcmp(line, "tables wait")) __atomic_store_n(&tables_go, 1, __ATOMIC_RELEASE);
            if (line[6]) WAIT_FOR(mod_file_list_old_version(&o), "what the tables say");
            const int now = mod_file_list_old_version(&o);
            __atomic_store_n(&tables_go, 0, __ATOMIC_RELEASE);
            printf("%s %d\n", now ? "known" : "looking", o.rows);
        } else if (!strncmp(line, "read ", 5)) mod_file_list_read(line + 5, NULL), says();
        else if (!strncmp(line, "begin ", 6)) mod_file_list_read(line + 6, NULL), puts(mod_file_list_reading(NULL, NULL) == MOD_FILE_READING ? "reading" : "?");
        else if (!strncmp(line, "pick ", 5)) {   // the choice is the last reading's own: gone while it is read again
            const ModFile *f;
            mod_file_list_reading(&f, NULL);
            char path[1100];
            snprintf(path, sizeof path, "%s", f->path);
            mod_file_list_read(path, f->layout.choices[atoi(line + 5)]), says();
        } else if (!strcmp(line, "take")) {
            ModFile *f = mod_file_list_take(), *none = mod_file_list_take();
            printf("%s %d %s, then %s\n", f ? "a file" : "none", f ? f->picked : 0, f ? f->layout.top : "", none ? "a file" : "none");
            free(f);
        } else if (!strcmp(line, "drop")) mod_file_list_drop(), says();
        fflush(stdout);
    }
    return 0;
}
