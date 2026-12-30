// The one-time copy of a feature's settings from xcx.ini to its mod (mod_carry.h). Only for a mod whose folder is the mod
// already (builtin_mods_moved): until then the feature reads these settings itself, and a folder of its id does nothing.
#include "mod_carry.h"
#include "builtin_mods.h"
#include "cfg.h"
#include "host.h"
#include "mod_page.h"
#include "mod_settings.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PATH_CAP 4200
#define RECORD_HEAD "# Mods whose settings were taken over from xcx.ini, once (runtime/mod_carry.c). Taking an id out does it again.\n"

// The values that turned one of these features off. Anything that is neither this nor a row's on_words is nobody's: a typo.
#define OFF_WORDS "off|original|0"

// key's value in xcx.ini itself, NULL when the file has none: cfg_get would also give the environment's, --set's and a
// device profile's.
static const char *file_value(const char *key) {
    const char *name, *v;
    for (int i = 0; key && (name = cfg_file_key_at(i, &v)); i++)
        if (!strcmp(name, key + 4)) return v;   // without "XCX_"
    return NULL;
}

// The value of a line "key = value", spaces around both left out; the line's length after it in *len. NULL: no such line.
static const char *line_value(const char *text, const char *key, size_t *len) {
    for (const char *p = text; p && *p;) {
        const char *e = p + strcspn(p, "\r\n"), *q = p + strspn(p, " \t");
        const size_t n = strlen(key);
        if (q < e && !strncmp(q, key, n)) {
            q += n;
            q += strspn(q, " \t");
            if (*q == '=') {
                q++;
                q += strspn(q, " \t");
                while (e > q && (e[-1] == ' ' || e[-1] == '\t')) e--;
                *len = e > q ? (size_t)(e - q) : 0;
                return q;
            }
        }
        p = e + strspn(e, "\r\n");
    }
    return NULL;
}

// library.ini "default = on".
static int default_on(const char *folder) {
    char path[PATH_CAP + 16];
    uint64_t size = 0;
    size_t n = 0;
    snprintf(path, sizeof path, "%s/library.ini", folder);
    char *text = (char *)plat_file_read(path, &size);
    const char *v = line_value(text, "default", &n);
    const int on = v && n == 2 && !memcmp(v, "on", 2);
    free(text);
    return on;
}

// mod-settings/<mod>.ini, beside xcx.exe (mod_data_pages.c, settings_dir_once).
static int settings_file(const char *mod, char *out, size_t cap) {
    char dir[PATH_CAP];
    if (!plat_exe_path(dir, sizeof dir)) return 0;
    char *s = strrchr(dir, '/'), *b = strrchr(dir, '\\');
    if (b && (!s || b > s)) s = b;
    if (!s || (size_t)(s - dir) + sizeof "mod-settings" >= sizeof dir) return 0;
    memcpy(s + 1, "mod-settings", sizeof "mod-settings");
    mod_settings_directory(dir);   // kept when it is set already
    return snprintf(out, cap, "%s/%s.ini", dir, mod) < (int)cap;
}

// Puts the setting's value v into the page's field, 0 when the page has no such field or value.
static int put(ModView *page, const char *field, const char *v) {
    for (int i = 0; i < page->field_count; i++) {
        ModField *f = &page->fields[i];
        if (strcmp(f->id, field)) continue;
        for (int o = 0; f->type == MOD_ENUM && o < f->option_count; o++)
            if (!strcmp(f->options[o].id, v)) return f->value = o, 1;
        if (f->type == MOD_ENUM) return 0;
        char *end;
        const long n = strtol(v, &end, 10);
        if (!*v || *end || n < f->minimum || n > f->maximum) return 0;
        return f->value = (int)n, 1;
    }
    return 0;
}

// The choices, into the mod's settings file: 0 when they could not be saved, or the file not be read, so that it is tried again.
// A page that has no such choice is no reason to: the next start would find the same. Nor is one this build refuses (a folder of
// a newer release has a key it doesn't know): the mod works with its default choice until a build that reads the page, and
// the player's is in the settings file for that one.
static int carry_choices(const ModCarry *r, const char *folder) {
    const char *v = file_value(r->key);
    if (!r->field || (v && r->on_words && !mod_carry_one_of(r->on_words, v))) v = NULL;   // off, or nobody knows it
    if (!v) return 1;   // nothing chosen: the page's defaults
    char path[PATH_CAP + 100];
    if (!settings_file(r->mod, path, sizeof path)) return 0;
    if (plat_fs_kind(path) != PLAT_FS_MISSING) return 1;   // the player's own choices, made in the mod: they win
    char json[PATH_CAP + 16], err[300] = "";
    uint64_t size = 0;
    snprintf(json, sizeof json, "%s/mod.json", folder);
    char *text = (char *)plat_file_read(json, &size);
    if (!text) return 0;
    // Read here, not through mod_data_pages.c: that keeps the page as it first saw it, and a choice that waits for the next
    // start would then wait for it now.
    ModView *page = calloc(1, sizeof *page);
    ModPageText *words = NULL;
    if (!page) return free(text), 0;
    snprintf(page->id, sizeof page->id, "%s", r->mod);
    const int got = mod_page_from_json(text, (size_t)size, page, &words, err, sizeof err);
    int set = 0, ok = got >= 0 && !err[0];   // err with 0: broken before any "settings"
    if (got == 1) {
        if (put(page, r->field, v)) set++;
        else rt_log("mod carry: %s: its settings have no %s = %s; its default stays", r->mod, r->field, v);
        if (set) ok = mod_settings_save(page);
        mod_page_text_free(words);
    } else if (!strncmp(err, MOD_PAGE_REFUSED, sizeof MOD_PAGE_REFUSED - 1) && r->on_words) {
        ModField *f = &page->fields[0];   // v is one of on_words, so the option's id is known without the page
        page->field_count = 1;
        f->type = MOD_ENUM, f->option_count = 1, f->value = 0;
        snprintf(f->id, sizeof f->id, "%s", r->field);
        snprintf(f->options[0].id, sizeof f->options[0].id, "%s", v);
        ok = mod_settings_save(page);
        rt_log("mod carry: %s: this build can't read its settings page (%s), so it runs with its default; %s = %s %s", r->mod, err,
               r->field, v, ok ? "is kept for a build that can" : "could NOT be kept");
    } else {
        rt_log("mod carry: %s: no settings page%s%s; the choice in xcx.ini is not taken over", r->mod, got ? ": " : "", err);
    }
    free(page);
    free(text);
    return ok;
}

// The record with these bytes; none, or only its heading: no ids yet.
static int write_record(const char *record, const char *text, size_t len) {
    return len ? plat_file_write_atomic(record, text, len) : plat_file_write_atomic(record, RECORD_HEAD, sizeof RECORD_HEAD - 1);
}

// Whether the record has the line id.
static int recorded(const char *text, const char *id) {
    const size_t n = strlen(id);
    for (const char *p = text; p && *p; p += strspn(p, "\r\n")) {
        const char *q = p + strspn(p, " \t");
        p += strcspn(p, "\r\n");
        if ((size_t)(p - q) >= n && !memcmp(q, id, n) && strspn(q + n, " \t") == (size_t)(p - q) - n) return 1;
    }
    return 0;
}

int mod_carry_run(void) {
    const char *dir = romfs_mods_dir();
    char record[PATH_CAP];
    if (!dir || snprintf(record, sizeof record, "%s/carried.txt", dir) >= (int)sizeof record) return 0;
    char *text = NULL;
    size_t len = 0;
    int done = 0, read = 0;
    for (const ModCarry *r = mod_carry_rows; r->mod; r++) {
        char folder[PATH_CAP], path[PATH_CAP + 16];
        if (!builtin_mods_moved(r->mod) || snprintf(folder, sizeof folder, "%s/%s", dir, r->mod) >= (int)sizeof folder) continue;
        snprintf(path, sizeof path, "%s/mod.json", folder);
        if (plat_fs_kind(path) != PLAT_FS_FILE) continue;
        if (!read) {
            uint64_t n = 0;
            read = 1;
            text = (char *)plat_file_read(record, &n);
            len = text ? (size_t)n : 0;
            if (!text && plat_fs_kind(record) != PLAT_FS_MISSING && plat_file_size(record) != 0) {
                rt_log("mod carry: %s can't be read; nothing is taken over from xcx.ini in this start", record);
                return 0;   // writing it again would lose the ids it has
            }
        }
        if (recorded(text, r->mod) || !builtin_mods_ours(r->mod)) continue;
        const char *v = file_value(r->key);
        const int known = v && mod_carry_one_of(r->on_words, v), off = v && mod_carry_one_of(OFF_WORDS, v);
        const int on = r->on_words && (known || (!off && default_on(folder)));
        // The choices, the record, the switch. What fails is tried again at the next start, and nothing after it is done: so the mod
        // is never on without the player's choice, and never switched on again after the player turned it off.
        if (!carry_choices(r, folder)) {
            rt_log("mod carry: %s: the choice in xcx.ini could NOT be saved for it; the next start tries again", r->mod);
            continue;
        }
        const size_t cap = len + sizeof RECORD_HEAD + strlen(r->mod) + 3;
        char *next = malloc(cap);
        if (!next) continue;
        const int n = snprintf(next, cap, "%s%s%s\n", len ? text : RECORD_HEAD, len && text[len - 1] != '\n' ? "\n" : "", r->mod);
        if (!write_record(record, next, (size_t)n)) {
            free(next);
            rt_log("mod carry: %s could NOT be written, so %s stays as it is; the next start tries again", record, r->mod);
            continue;
        }
        // a mod in romfs-enabled.txt already stays where it is, on; nothing is ever turned off here
        if (on && !romfs_mods_set(r->mod, 1)) {
            const int out = write_record(record, text, len);   // the id goes out again
            free(next);
            rt_log("mod carry: %s could NOT be turned on; %s", r->mod,
                   out ? "the next start tries again" : "nor taken out of the record: turn it on in the Mods tab");
            continue;
        }
        free(text);
        text = next, len = (size_t)n;
        done++;
        rt_log("mod carry: %s: %s", r->mod,
               !r->on_words ? "its settings taken over from xcx.ini" : on ? "on, as xcx.ini or its default has it" : "not turned on");
    }
    free(text);
    return done;
}
