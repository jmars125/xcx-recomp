// What mods need of each other (mod_catalog_deps.h): the state of every depends / conflicts entry, and the health that
// follows.
#include "mod_catalog_deps.h"
#include "ui_text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The rows by id, so a set of CAT_MODS_MAX rows with all their entries is looked up in a moment. One caller at a time.
static const CatRow *sorting;
static int by_id(const void *a, const void *b) {
    const int x = *(const int *)a, y = *(const int *)b, c = strcmp(sorting[x].id, sorting[y].id);
    return c ? c : x - y;
}
static void sort_ids(const CatRow *rows, int n, int *order) {
    for (int i = 0; i < n; i++) order[i] = i;
    sorting = rows;
    qsort(order, (size_t)n, sizeof *order, by_id);
}
// The row of the mod with this id, -1 when it is not installed.
static int find_in(const CatRow *rows, int n, const int *order, const char *id) {
    int lo = 0, hi = n;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (strcmp(rows[order[mid]].id, id) < 0) lo = mid + 1;
        else hi = mid;
    }
    return lo < n && !strcmp(rows[order[lo]].id, id) ? order[lo] : -1;
}

// What to call the mod an entry names, rows[j]: its name when it is installed (j >= 0), else the id.
static const char *name_of(const CatRow *rows, int j, const char *id) {
    return j >= 0 && rows[j].name[0] ? rows[j].name : id;
}

// cat_version_matches for an entry: -1 too when its "version" couldn't be kept.
static int matches(const char *version, const CatDep *d) {
    return d->range_bad ? -1 : cat_version_matches(version, d->range);
}

// CAT_DEP_MET / OFF / MISSING / WRONG_VERSION of one depends entry whose mod is rows[j] (j < 0: not installed).
static int need_state(const CatRow *rows, int j, const CatDep *d) {
    if (j < 0) return CAT_DEP_MISSING;
    if (matches(rows[j].version, d) < 1) return CAT_DEP_WRONG_VERSION;
    return rows[j].on ? CAT_DEP_MET : CAT_DEP_OFF;
}

// Does a conflicts entry mean this version of its mod? A range or a version that can't be read counts as a conflict:
// better a needless line than two clashing mods left on in silence.
static int clashes_with(const CatDep *c, const char *version) {
    unsigned v[3];
    return matches(version, c) != 0 || !cat_version_parse(version, v);
}

// CAT_WHY holds the longest of these whole: a name, a range in words and a version.
static void say(char out[CAT_WHY], UiTextId id, const char *a, const char *b) {
    snprintf(out, CAT_WHY, menu_text(id), a, b);
}

// The reason an entry that is missing or at a wrong version gives, with the mod as "Weather Core 1.2 or later", or just
// its name when any version will do.
static void unmet_reason(char out[CAT_WHY], const CatRow *rows, int j, const CatDep *d) {
    char words[CAT_LINE], label[CAT_NAME + CAT_LINE];
    cat_range_words(d->range, words, sizeof words);
    snprintf(label, sizeof label, "%s%s%s", d->name, words[0] ? " " : "", words);
    if (j < 0) say(out, UI_CAT_NEED_MISSING, label, "");
    else if (matches(rows[j].version, d) < 0) say(out, UI_CAT_NEED_BAD_RANGE, label, "");
    else if (!rows[j].version[0]) say(out, UI_CAT_NEED_NO_VERSION, label, "");
    else say(out, UI_CAT_NEED_HAS, label, rows[j].version);
}

void cat_deps_apply(CatRow *rows, int n) {
    // stuck: can't run whatever is turned on (missing, wrong version, or blocked by itself).
    // broken: can't run as things stand (stuck, or on with something it needs off or broken).
    static unsigned char stuck[CAT_MODS_MAX], broken[CAT_MODS_MAX];
    static int dep_health[CAT_MODS_MAX], order[CAT_MODS_MAX];
    static int need_row[CAT_MODS_MAX][CAT_NEEDS];   // the row of each depends entry's mod, -1: not installed
    static int clash[CAT_MODS_MAX];                 // the first row that is on and conflicts with this one, n: none
    static char dep_why[CAT_MODS_MAX][CAT_WHY];
    if (n > CAT_MODS_MAX) n = CAT_MODS_MAX;
    sort_ids(rows, n, order);
    for (int i = 0; i < n; i++) clash[i] = n;

    for (int i = 0; i < n; i++) {
        CatRow *r = &rows[i];
        if (!r->dep_applied) {
            r->own_health = r->health;
            memcpy(r->own_why, r->health_why, sizeof r->own_why);
            r->dep_applied = 1;
        }
        dep_health[i] = CAT_HEALTH_OK;
        dep_why[i][0] = 0;
        stuck[i] = r->own_health == CAT_HEALTH_BLOCKED;

        const CatDep *off = 0;
        for (int d = 0; d < r->need_count; d++) {
            CatDep *dep = &r->needs[d];
            const int j = need_row[i][d] = find_in(rows, n, order, dep->id);
            snprintf(dep->name, sizeof dep->name, "%s", name_of(rows, j, dep->id));
            dep->state = need_state(rows, j, dep);
            if ((dep->state == CAT_DEP_MISSING || dep->state == CAT_DEP_WRONG_VERSION) &&
                dep_health[i] != CAT_HEALTH_BLOCKED) {
                dep_health[i] = CAT_HEALTH_BLOCKED;
                stuck[i] = 1;
                unmet_reason(dep_why[i], rows, j, dep);
            }
            if (dep->state == CAT_DEP_OFF && r->on && !off) off = dep;
        }
        if (off && dep_health[i] != CAT_HEALTH_BLOCKED) {
            dep_health[i] = CAT_HEALTH_BLOCKED;
            say(dep_why[i], UI_CAT_NEED_OFF, off->name, "");
        }
        broken[i] = stuck[i] || dep_health[i] == CAT_HEALTH_BLOCKED;

        for (int c = 0; c < r->conflict_count; c++) {
            CatDep *con = &r->conflicts[c];
            const int j = find_in(rows, n, order, con->id);
            snprintf(con->name, sizeof con->name, "%s", name_of(rows, j, con->id));
            if (j < 0) con->state = CAT_DEP_MISSING;
            else if (!clashes_with(con, rows[j].version)) con->state = CAT_DEP_MET;
            else con->state = rows[j].on ? CAT_DEP_CONFLICT_ON : CAT_DEP_OFF;
            if (con->state == CAT_DEP_CONFLICT_ON && r->on && j != i) {   // said on both, whichever lists it
                if (j < clash[i]) clash[i] = j;
                if (i < clash[j]) clash[j] = i;
            }
        }
    }

    // What a needed mod can't do, the mods that need it can't either: spread until nothing changes (a cycle ends
    // because the flags only ever go from 0 to 1).
    for (int changed = 1; changed;) {
        changed = 0;
        for (int i = 0; i < n; i++) {
            const CatRow *r = &rows[i];
            for (int d = 0; d < r->need_count; d++) {
                const int j = need_row[i][d];
                if (j < 0) continue;
                const int now_stuck = stuck[j] && !stuck[i];
                const int now_broken = (stuck[j] || (r->on && broken[j])) && !broken[i];
                if (!now_stuck && !now_broken) continue;
                stuck[i] |= stuck[j];
                broken[i] = 1;
                if (dep_health[i] != CAT_HEALTH_BLOCKED) {
                    dep_health[i] = CAT_HEALTH_BLOCKED;
                    say(dep_why[i], UI_CAT_NEED_CANT_RUN, rows[j].name, "");
                }
                changed = 1;
            }
        }
    }

    for (int i = 0; i < n; i++) {
        CatRow *r = &rows[i];
        if (dep_health[i] == CAT_HEALTH_OK && clash[i] < n) {
            dep_health[i] = CAT_HEALTH_NOTE;
            say(dep_why[i], UI_CAT_CONFLICT, rows[clash[i]].name, "");
        }
        const int use_deps = dep_health[i] != CAT_HEALTH_OK && dep_health[i] >= r->own_health;
        r->health = use_deps ? dep_health[i] : r->own_health;
        memcpy(r->health_why, use_deps ? dep_why[i] : r->own_why, sizeof r->health_why);
    }
}
