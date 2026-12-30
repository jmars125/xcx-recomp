// runtime/mod_carry.c on its own, for tests/mod_carry_test.py: mod_carry_check <mods folder> <xcx.ini> runs mod_carry_run once
// with the real reader of xcx.ini (cfg.c), settings pages (mod_page.c) and settings files (mod_settings.c, in mod-settings
// beside this exe). romfs-enabled.txt is kept the simple way. Prints "log <line>" a log line, "set <id> <on>" a switch and
// "copied <n>". The environment: CARRY_WAITS=<id>, whose feature is not moved yet; CARRY_FAIL=list|record|end, what can't be
// written ("end": the process ends where the record would be written, as a start cut short).
#include "../runtime/cfg.h"
#define plat_file_write_atomic record_write
#include "../runtime/mod_carry.c"
#undef plat_file_write_atomic
#include <stdarg.h>

static const char *dir;
static int fails(const char *what) {
    const char *f = getenv("CARRY_FAIL");
    return f && !strcmp(f, what);
}
int plat_file_write_atomic(const char *path, const void *data, size_t n);
int record_write(const char *path, const void *data, size_t n) {
    if (fails("end")) fflush(stdout), _Exit(0);
    return !fails("record") && plat_file_write_atomic(path, data, n);
}
int builtin_mods_moved(const char *id) {
    const char *w = getenv("CARRY_WAITS");
    return !w || strcmp(w, id);
}
const char *romfs_mods_dir(void) { return dir; }
int builtin_mods_ours(const char *id) {   // builtin_mods.c's, tested in tests/builtin_mods_test.py
    char path[1200];
    uint64_t size = 0;
    size_t n = 0;
    snprintf(path, sizeof path, "%s/%s/library.ini", dir, id);
    char *text = (char *)plat_file_read(path, &size);
    const char *v = line_value(text, "builtin", &n);
    const int ours = v && n == 1 && *v == '1';
    free(text);
    return ours;
}
int romfs_mods_set(const char *id, int on) {
    printf("set %s %d\n", id, on);
    char path[1200], out[8192];
    uint64_t size = 0;
    snprintf(path, sizeof path, "%s/romfs-enabled.txt", dir);
    if (fails("list")) return 0;
    char *text = (char *)plat_file_read(path, &size);
    if (recorded(text, id)) return 1;
    const int n = snprintf(out, sizeof out, "%s%s\n", text ? text : "", id);
    free(text);
    return plat_file_write_atomic(path, out, (size_t)n);
}
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("log ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}
void rt_fatal(const char *fmt, ...) {
    printf("fatal %s\n", fmt);
    exit(3);
}
void rt_mods_shutdown(void) {}   // plat_exit calls it in the game

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    dir = argv[1];
    cfg_load(argv[2]);
    printf("copied %d\n", mod_carry_run());
    return 0;
}
