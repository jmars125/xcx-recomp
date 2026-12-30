// One case of runtime/creator_fit.c on a profile folder tests/creator_fit_check.py made: it compares the file left behind.
//
//   creator_fit_check <case> <profile folder>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "creator_fit.h"
#include "host.h"
#include "plat_mutex_check.h"
#include "platform/platform.h"

static uint64_t ticks = 1000;
uint64_t frame_step_ticks(void) { return ticks; }
static char last_log[1024];
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_log, sizeof last_log, fmt, ap);
    va_end(ap);
}
static RtConfig config;
const RtConfig *rt_config(void) { return &config; }
static int writes;
int plat_file_write_atomic(const char *path, const void *data, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    int ok = fwrite(data, 1, n, f) == n;
    ok &= fclose(f) == 0;
    writes++;
    return ok;
}

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int put(uint32_t face, uint32_t item, int size, int x, int y, int z, int tilt) {
    return creator_fit_put(face, item, (CreatorFit){(int16_t)size, (int16_t)x, (int16_t)y, (int16_t)z, (int16_t)tilt});
}
static int is(uint32_t face, uint32_t item, int size, int x, int y, int z, int tilt) {
    CreatorFit v;
    int has = creator_fit_get(face, item, &v), changed = size != 100 || x || y || z || tilt;
    return has == changed && v.size == size && v.x == x && v.y == y && v.z == z && v.tilt == tilt;
}
static int unset(uint32_t face, uint32_t item) { return is(face, item, 100, 0, 0, 0, 0); }

#define LIST 0xcdf26da00f3223d9ull   // a list of facial hair styles
static int is_facial(uint32_t face, int beard, uint32_t style, uint64_t styles, int size, int tilt) {
    CreatorFit v;
    int has = creator_fit_get_facial(face, beard, style, styles, &v);
    return has == (size != 100 || tilt) && v.size == size && v.tilt == tilt && !v.x && !v.y && !v.z;
}
static int put_facial(uint32_t face, int beard, uint32_t style, uint64_t styles, int size, int tilt) {
    return creator_fit_put_facial(face, beard, style, styles, (CreatorFit){(int16_t)size, 0, 0, 0, (int16_t)tilt});
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    const char *name = argv[1];
    config.profile = argv[2];
    if (!strcmp(name, "values")) {
        CHECK(!creator_fit_any() && unset(0, 100) && creator_fit_changes() == 0, "no file: a value");
        CHECK(put(0, 100, 110, 0, 0, 0, 0) && is(0, 100, 110, 0, 0, 0, 0), "a value not kept");
        CHECK(put(9, 80, 90, 0, 0, 0, -50) && put(0, 100, 120, 1, -20, 30, 5), "values refused");
        CHECK(is(0, 100, 120, 1, -20, 30, 5) && is(9, 80, 90, 0, 0, 0, -50) && unset(9, 100) && unset(0, 80), "the values of one were given to another");
        uint32_t was = creator_fit_changes();
        CHECK(was == 3 && creator_fit_any(), "%u changes counted, not 3", was);
        CHECK(put(0, 100, 120, 1, -20, 30, 5) && put(3, 100, 100, 0, 0, 0, 0) && creator_fit_changes() == was, "the same values again count as a change");
        CHECK(!put(14, 100, 110, 0, 0, 0, 0) && !put(0, 0, 110, 0, 0, 0, 0) && !put(0, 70000, 110, 0, 0, 0, 0) && !put(0, 100, 49, 0, 0, 0, 0) &&
              !put(0, 100, 151, 0, 0, 0, 0) && !put(0, 100, 100, 101, 0, 0, 0) && !put(0, 100, 100, 0, -101, 0, 0) &&
              !put(0, 100, 100, 0, 0, 101, 0) && !put(0, 100, 100, 0, 0, 0, 51), "a value outside the limits was taken");
        CHECK(creator_fit_changes() == was && is(0, 100, 120, 1, -20, 30, 5), "a refused value changed something");
        creator_fit_flush();
        CHECK(writes == 1, "%d writes", writes);
        creator_fit_flush(), creator_fit_present();
        CHECK(writes == 1, "written again with nothing changed");
    } else if (!strcmp(name, "facial")) {   // a mustache, a beard and a hairstyle of one number are three things, and so are two lists' styles
        CHECK(put_facial(5, 0, 1, LIST, 120, 0) && !creator_fit_any() && put_facial(5, 0, 1, LIST, 100, 0), "a mustache's values count as a hairstyle's");
        CHECK(put(0, 3, 110, 0, 0, 0, 0) && put_facial(0, 0, 3, LIST, 120, 0) && put_facial(0, 1, 3, LIST, 130, -5) && put_facial(0, 1, 3, 1, 140, 0) &&
              put_facial(6, 1, 8, LIST, 90, 0), "facial values refused");
        CHECK(is(0, 3, 110, 0, 0, 0, 0) && is_facial(0, 0, 3, LIST, 120, 0) && is_facial(0, 1, 3, LIST, 130, -5) && is_facial(0, 1, 3, 1, 140, 0) &&
              is_facial(1, 1, 3, LIST, 100, 0) && is_facial(0, 0, 3, 1, 100, 0), "the values of one were given to another");
        uint32_t was = creator_fit_changes();
        CHECK(!put_facial(7, 1, 1, LIST, 110, 0) && !put_facial(0, 0, 5, LIST, 110, 0) && !put_facial(0, 1, 9, LIST, 110, 0) && !put_facial(0, 1, 0, LIST, 110, 0) &&
              !put_facial(0, 1, 1, LIST, 151, 0) && creator_fit_changes() == was, "a female face, a style past the list or a size outside the limits was taken");
        CHECK(put_facial(6, 1, 8, LIST, 100, 0) && is_facial(6, 1, 8, LIST, 100, 0) && creator_fit_changes() == was + 1, "the unchanged beard keeps its line");
        creator_fit_flush();
    } else if (!strcmp(name, "facial_read")) {   // the mustache and beard lines of a file are read, and kept at the next write
        const struct { uint32_t face; int beard; uint32_t style; CreatorFit v; } want[] = {
            {0, 0, 4, {150, 100, -100, 100, -50}}, {6, 1, 8, {90, -1, 2, -3, 4}}, {5, 1, 5, {100, 0, -7, 0, 0}}};
        for (size_t i = 0; i < sizeof want / sizeof *want; i++) {
            CreatorFit v;
            CHECK(creator_fit_get_facial(want[i].face, want[i].beard, want[i].style, LIST, &v) && !memcmp(&v, &want[i].v, sizeof v),
                  "line %zu not read: %d %d %d %d %d", i, v.size, v.x, v.y, v.z, v.tilt);
        }
        CHECK(creator_fit_changes() == 1 && !creator_fit_any(), "facial lines count as a hairstyle's, or reading them as no change");
        creator_fit_flush();
        CHECK(writes == 0, "a file only read was written");
        put(0, 100, 130, 0, 0, 0, 0);
        creator_fit_flush();
    } else if (!strcmp(name, "removed")) {
        CHECK(is(0, 100, 120, 1, -20, 30, 5), "the file's values not read");
        CHECK(creator_fit_any() && put(0, 100, 100, 0, 0, 0, 0) && unset(0, 100), "the unchanged hairstyle keeps a line");
        CHECK(creator_fit_any() == !unset(1, 100), "hairstyles with values: %d", creator_fit_any());
        creator_fit_flush();
    } else if (!strcmp(name, "idle")) {   // written once nothing changed for a second
        put(0, 100, 120, 0, 0, 0, 0);
        for (int i = 0; i < 59; i++) ticks++, creator_fit_present();
        put(0, 100, 110, 0, 0, 0, 0);
        for (int i = 0; i < 59; i++) ticks++, creator_fit_present();
        CHECK(writes == 0, "written before a second without a change");
        ticks++, creator_fit_present();
        CHECK(writes == 1, "not written after a second");
    } else if (!strcmp(name, "read")) {
        CHECK(creator_fit_changes() == 0, "a change before the file was read");
        CHECK(creator_fit_any(), "the first question does not read the file");
        CHECK(is(0, 100, 120, 1, -20, 30, 5) && is(13, 374, 50, -100, 100, -100, 50), "the file's values not read");
        CHECK(creator_fit_changes() == 1, "reading lines does not count as a change");
        creator_fit_flush();
        CHECK(writes == 0, "a file only read was written");
    } else if (!strcmp(name, "damaged")) {
        CHECK(is(0, 100, 120, 1, -20, 30, 5) && is(3, 100, 110, 0, 0, 0, 0) && unset(1, 100) && unset(2, 100), "a damaged file's good lines not read");
        put(4, 100, 130, 0, 0, 0, 0);
        creator_fit_flush();
    } else if (!strcmp(name, "refused")) {   // kept for the run, never written
        CHECK(!creator_fit_any() && unset(0, 100) && strstr(last_log, "left as it is"), "a file of another kind was read: %s", last_log);
        CHECK(put(0, 100, 130, 0, 0, 0, 0) && is(0, 100, 130, 0, 0, 0, 0), "a change is not kept for the run");
        creator_fit_flush();
        CHECK(writes == 0, "a refused file was written");
    } else if (!strcmp(name, "full")) {
        CHECK(is(0, 100, 110, 0, 0, 0, 0) && is(511 % 14, 611, 110, 0, 0, 0, 0), "a full file not read");
        CHECK(put(5, 2000, 130, 0, 0, 0, 0) && strstr(last_log, "is dropped"), "the drop was not logged: %s", last_log);
        CHECK(unset(0, 100) && is(5, 2000, 130, 0, 0, 0, 0), "the hairstyle changed the longest time ago was not dropped");
        creator_fit_flush();
    } else if (!strcmp(name, "no_profile")) {
        config.profile = NULL;
        CHECK(put(0, 100, 130, 0, 0, 0, 0) && is(0, 100, 130, 0, 0, 0, 0), "no profile folder: a change is not kept for the run");
        creator_fit_flush();
        CHECK(writes == 0, "no profile folder: written");
    } else {
        CHECK(0, "no case %s", name);
    }
    return failures != 0;
}
