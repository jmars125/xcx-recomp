// The player's own mod files: see mod_files.h.
#include "mod_files.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "builtin_mods.h"
#include "mod_json.h"
#include "mod_limits.h"
#include "mod_name.h"
#include "mod_read.h"
#include "mod_zip.h"
#include "platform/platform.h"
#include "rom_archive.h"
#include "romfs_mods.h"
#include "sha256.h"
#include "text_clean.h"

#define BLOCK (1u << 20)

// ---- errors

const char *mod_file_error_text(const ModFileError *e) {
    static const char *const archive[] = {
        [MOD_AR_OPEN] = "the file could not be opened",
        [MOD_AR_KIND] = "the file is not a zip, RAR or 7z archive",
        [MOD_AR_DAMAGED] = "the archive is damaged; download it again",
        [MOD_AR_LOCKED] = "the archive is locked with a password",
        [MOD_AR_VOLUME] = "the file is one piece of an archive in several files",
        [MOD_AR_METHOD] = "the archive uses a compression that can't be read",
        [MOD_AR_UNSAFE] = "the archive has an unsafe entry",
        [MOD_AR_MANY] = "the archive has too many files",
        [MOD_AR_LARGE] = "the archive is too large",
        [MOD_AR_DISK] = "the disk doesn't have enough room",
        [MOD_AR_WRITE] = "a file could not be written",
        [MOD_AR_TWICE] = "the archive has a file twice",
        [MOD_AR_CHANGED] = "the file changed while it was read",
        [MOD_AR_MEMORY] = "there is not enough memory",
        [MOD_AR_BIG_FILE] = "the zip has a file too large to unpack; pack it as a 7z",
        [MOD_AR_NO_START] = "the archive reader could not be started",
        [MOD_AR_STOPPED] = "the archive can't be read: its reader stopped",
        [MOD_AR_SILENT] = "the archive can't be read: its reader hung",
        [MOD_AR_CANCELED] = "it was canceled",
    };
    static const char *const layout[] = {
        [MOD_LAYOUT_EMPTY] = "the archive is empty",
        [MOD_LAYOUT_NO_FILES] = "the archive has no files of this game",
        [MOD_LAYOUT_INNER] = "the archive only holds another archive; unpack it once first",
        [MOD_LAYOUT_SEVERAL] = "the archive holds several versions of the mod",
        [MOD_LAYOUT_OTHER_GAME] = "the archive is for another game",
        [MOD_LAYOUT_TWICE] = "the archive has a file twice",
        [MOD_LAYOUT_CLASH] = "the archive has a file where another one needs a folder",
        [MOD_LAYOUT_NO_MEMORY] = "there is not enough memory",
    };
    if (e->archive) return archive[e->archive];
    if (e->layout) return layout[e->layout];
    return e->other == MOD_FILE_NO_GAME ? "the game's own files can't be read yet"
           : e->other == MOD_FILE_NOT_IT ? "the file is not the one the mod library lists"
           : e->other == MOD_FILE_NEEDS_GAME ? "it needs a newer version of the game"
           : e->other == MOD_FILE_SCRIPT ? "the mod runs code of its own, which nobody said yes to or whose place in the archive can't be told"
           : e->other == MOD_FILE_SCRIPT_LISTED ? "the mod library lists the file as one without code, and it has some"
           : e->other == MOD_FILE_SCRIPT_INI ? "it has a mod.ini and files for the game, of which the game uses only one"
           : e->other == MOD_FILE_ID_TAKEN ? "a mod of the mod library or of XCX Recomp has its id"
           : e->other == MOD_FILE_LISTED ? "the file is only the game files of a mod of the mod library, which installs it whole" : "";
}

static int library_why(const ModFileError *e) {
    switch (e->archive) {
    case MOD_AR_OK: break;
    case MOD_AR_DISK: return MODLIB_WHY_SPACE;
    case MOD_AR_WRITE: return MODLIB_WHY_CANT_WRITE;
    case MOD_AR_CANCELED: return MODLIB_WHY_STOPPED;
    case MOD_AR_OPEN: case MOD_AR_MEMORY: case MOD_AR_NO_START: return MODLIB_WHY_OTHER;
    default: return MODLIB_WHY_BAD_FILE;
    }
    if (e->other) return e->other == MOD_FILE_NOT_IT ? MODLIB_WHY_CHECKSUM : e->other == MOD_FILE_NEEDS_GAME ? MODLIB_WHY_NEEDS_GAME
                              : e->other == MOD_FILE_SCRIPT || e->other == MOD_FILE_SCRIPT_LISTED ? MODLIB_WHY_SCRIPT
                              : e->other == MOD_FILE_NO_GAME ? MODLIB_WHY_OTHER : MODLIB_WHY_BAD_FILE;
    return e->layout == MOD_LAYOUT_NO_MEMORY ? MODLIB_WHY_OTHER : MODLIB_WHY_BAD_FILE;
}

static int archive_error(ModFileError *err, int why, const char *detail) {
    memset(err, 0, sizeof *err);
    err->archive = why;
    snprintf(err->detail, sizeof err->detail, "%s", detail);
    return 0;
}

// ---- which file it is

// Reads the file at path, hashes it and, with copy, writes it there; at most cap + 1 bytes. MOD_AR_*. done: bytes of it so far.
static int hash_file(const char *path, const char *copy, uint64_t cap, char sha[65], ModArchiveTick tick, void *ctx) {
    PlatFile *in = plat_file_open_shared(path), *out = NULL;
    int err = 0, why = MOD_AR_OK;
    if (!in) return MOD_AR_OPEN;
    uint8_t *buf = malloc(BLOCK);
    if (!buf) why = MOD_AR_MEMORY;
    if (!why && copy && !(out = plat_fs_create(copy, &err))) why = MOD_AR_WRITE;
    Sha256 s;
    sha256_init(&s);
    uint64_t at = 0, said = plat_now_ms();
    while (!why && at <= cap) {
        const uint32_t want = cap + 1 - at < BLOCK ? (uint32_t)(cap + 1 - at) : BLOCK;
        const int64_t n = plat_file_pread(in, buf, want, at);
        if (n < 0) why = MOD_AR_OPEN;
        if (n <= 0) break;
        sha256_update(&s, buf, (size_t)n);
        if (out && plat_file_pwrite(out, buf, (uint32_t)n, at) != n) why = MOD_AR_WRITE;
        at += (uint64_t)n;
        if (tick && plat_now_ms() - said >= 250) {
            said = plat_now_ms();
            if (!tick(at, ctx)) why = MOD_AR_CANCELED;
        }
    }
    uint8_t d[32];
    sha256_final(&s, d);
    for (int i = 0; i < 32; i++) snprintf(sha + 2 * i, 3, "%02x", d[i]);
    plat_file_close(in);
    if (out) plat_file_close(out);
    free(buf);
    if (!why && at > cap) why = MOD_AR_CHANGED;   // it grew
    return why;
}

// The files hashed in this run, so that a list looked at again asks nothing of the disk.
typedef struct { uint64_t path; int64_t size, mtime; char sha[65]; } Known;
static Known known[256];
static unsigned nknown;
static PlatMutex known_lock = PLAT_MUTEX_INIT;

static uint64_t text_hash(const char *s) {   // FNV-1a
    uint64_t h = 14695981039346656037ull;
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 1099511628211ull;
    return h;
}
static int known_sha(const char *path, int64_t size, int64_t mtime, char sha[65]) {
    const uint64_t h = text_hash(path);
    int found = 0;
    plat_mutex_lock(&known_lock);
    for (unsigned i = 0; i < nknown && i < 256 && !found; i++)
        if (known[i].path == h && known[i].size == size && known[i].mtime == mtime) memcpy(sha, known[i].sha, 65), found = 1;
    plat_mutex_unlock(&known_lock);
    return found;
}
static void know(const char *path, int64_t size, int64_t mtime, const char sha[65]) {
    plat_mutex_lock(&known_lock);
    Known *k = &known[nknown++ % 256];
    k->path = text_hash(path), k->size = size, k->mtime = mtime;
    memcpy(k->sha, sha, 65);
    plat_mutex_unlock(&known_lock);
}

// ---- a file the library doesn't know: its name and id, as installer/mods.py gives them (archive_name, slug)

static int digits(const char *s, size_t n) {
    size_t i = 0;
    while (i < n && s[i] >= '0' && s[i] <= '9') i++;
    return n && i == n;
}

// The mod's name from the file's: without its ending, the " (1)" of a second download and the tail of a Nexus Mods download,
// "-<mod id>-<version parts>-<upload time>".
void mod_file_title(const char *path, char out[96]) {
    char s[1024];
    const char *base = path;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\') base = p + 1;
    snprintf(s, sizeof s, "%s", base);
    char *dot = strrchr(s, '.');
    if (dot && dot > s) *dot = 0;
    text_clean(s, 0);
    size_t n = strlen(s);
    if (n > 4 && s[n - 1] == ')') {
        char *open = strrchr(s, '(');
        if (open > s + 1 && open[-1] == ' ' && digits(open + 1, (size_t)(s + n - 2 - open)) && s + n - 2 - open <= 2) open[-1] = 0;
    }
    // the parts between '-', from the back: at least three of digits behind a name, the last one a time of 9 digits or more
    char *cut = NULL, *last = strrchr(s, '-');
    if (last && strlen(last + 1) >= 9 && digits(last + 1, strlen(last + 1))) {
        int parts = 1;
        for (char *end = last; end > s; parts++) {
            char *at = end - 1;
            while (at > s && *at != '-') at--;
            if (*at != '-' || !digits(at + 1, (size_t)(end - at - 1))) break;
            end = at;
            if (parts >= 2) cut = at;
        }
    }
    if (cut) *cut = 0;
    n = strlen(s);
    if (n > 95) {   // whole letters only
        n = 95;
        while (n && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
        s[n] = 0;
    }
    snprintf(out, 96, "%s", s[0] ? s : "Mod");
}

// The names of folders that say nothing about a mod, which mod_library.c, normalise_one, moves into one of their own: a bare romfs folder and
// the Switch's layouts. A title id is also how another game's mod is told. installer/mods.py, WRAPPERS, has the same.
static int wrapper(const char *id) {
    return !strcasecmp(id, "romfs") || !strcasecmp(id, "atmosphere") || !strcasecmp(id, "contents") ||
           (strlen(id) == 16 && strspn(id, "0123456789abcdefABCDEF") == 16);
}

// The id for a name that is none, or has a meaning of its own in the mods folder: "aux.zip", "enabled.txt.zip" and "romfs.zip" are names
// like others.
static void usable_id(char id[65]) {
    static const char *const files[] = {"txt", "json", "ini", "log", "tmp", "part", "bak", "zip", "rar", "7z"};
    char *dot = strrchr(id, '.');
    for (size_t i = 0; dot && i < sizeof files / sizeof *files; i++)
        if (!strcmp(dot + 1, files[i])) { *dot = '-'; break; }
    if (mod_read_id_ok(id) && !wrapper(id)) return;
    char s[80];
    snprintf(s, sizeof s, "mod-%s", id);
    snprintf(id, 65, "%.64s", s);
    for (size_t n = strlen(id); n && strchr("-._", id[n - 1]);) id[--n] = 0;
}

// A mod id from a name, as mod_library.c, slug.
static void title_id(const char *text, char out[65]) {
    char s[128] = "mod-";
    size_t n = 4;
    for (const unsigned char *p = (const unsigned char *)text; *p && n < sizeof s - 1; p++) {
        char c = *p >= 'A' && *p <= 'Z' ? (char)(*p + 32) : (char)*p;
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_')) c = '-';
        if (c == '-' && s[n - 1] == '-') continue;
        s[n++] = c;
    }
    s[n] = 0;
    char *b = s + 4;
    while (*b && strchr("-._", *b)) b++;
    if (*b < 'a' || *b > 'z') memmove(s + 4, b, strlen(b) + 1), b = s;
    snprintf(out, 65, "%.64s", b);
    n = strlen(out);
    while (n && strchr("-._", out[n - 1])) out[--n] = 0;
    usable_id(out);
}

// Whether the library's list has a mod with this id: 1; or one whose part it would be, "<mod>.<part>": where the dot is, never 1.
static int listed_id(const ModLibView *v, const char *id) {
    for (int i = 0; v && i < v->count; i++) {
        const char *of = v->rows[i].in_library || v->rows[i].id_listed ? v->rows[i].id : v->rows[i].group;
        const size_t n = strlen(of);
        if (n && !strncmp(id, of, n) && (!id[n] || id[n] == '.')) return id[n] ? (int)n + 1 : 1;
    }
    return 0;
}

// The id of its name, with a number when something has it: names in Cyrillic letters all give "mod".
static void own_id(ModFile *f, const ModLibView *v, int (*taken)(const char *id, void *ctx), void *ctx) {
    char base[65], path[4400];
    title_id(f->row.name, base);
    for (int at; (at = listed_id(v, base)) > 1;) base[at - 1] = '-';   // no number makes that another mod's
    snprintf(f->row.id, sizeof f->row.id, "%s", base);
    for (int k = 2; k < 10000; k++) {
        snprintf(path, sizeof path, "%s/%s", romfs_mods_dir(), f->row.id);
        if (!builtin_mods_ships(f->row.id) && plat_fs_kind(path) == PLAT_FS_MISSING && !listed_id(v, f->row.id) && !(taken && taken(f->row.id, ctx))) return;
        char tail[8];
        const int n = snprintf(tail, sizeof tail, "-%d", k);
        snprintf(f->row.id, sizeof f->row.id, "%.*s%s", 64 - n, base, tail);
    }
}

void mod_file_own_id(ModFile *f, int (*taken)(const char *id, void *ctx), void *ctx) {
    if (f->sha256[0] || f->replaces || f->code_id[0]) return;
    ModLibView *v = calloc(1, sizeof *v);
    if (v) modlib_snapshot(v);
    own_id(f, v, taken, ctx);
    free(v);
}

static void own_row(ModFile *f) {
    memset(&f->row, 0, sizeof f->row);
    mod_file_title(f->path, f->row.name);
    own_id(f, NULL, NULL, NULL);
    strcpy(f->row.kind, "romfs");
    char head[4] = "";
    PlatFile *in = plat_file_open_shared(f->path);
    if (in) plat_file_pread(in, head, 4, 0), plat_file_close(in);
    snprintf(f->row.source, sizeof f->row.source, "%s", !memcmp(head, "Rar!", 4) ? "rar" : !memcmp(head, "PK", 2) ? "zip" : "archive");
}

int mod_file_know(ModFile *f, const char *path, ModArchiveTick tick, void *ctx) {
    memset(f, 0, sizeof *f);
    if (snprintf(f->path, sizeof f->path, "%s", path) >= (int)sizeof f->path) return 0;
    if (!plat_file_stat(path, &f->size, &f->mtime) || f->size < 0) return 0;
    ModLibListed *all = f->size ? malloc(MODLIB_LISTED * sizeof *all) : NULL;
    const int n = all ? modlib_listed(NULL, (uint64_t)f->size, all, MODLIB_LISTED) : 0;
    int ok = 1;
    if (n) {
        char sha[65];
        if (!known_sha(path, f->size, f->mtime, sha)) {
            ok = !hash_file(path, NULL, (uint64_t)f->size, sha, tick, ctx);
            if (ok) know(path, f->size, f->mtime, sha);
        }
        for (int i = 0; ok && i < n && !f->sha256[0]; i++)
            if (!strcmp(sha, all[i].sha256)) f->row = all[i].row, f->game_files = all[i].game_files, memcpy(f->sha256, sha, sizeof sha);
    }
    free(all);
    if (ok && !f->sha256[0]) own_row(f);
    return ok;
}

// ---- what is in it

static int game_has(const char *path, int archive_only, void *ctx) {
    (void)ctx;
    return rom_archive_has(path, archive_only);
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int ends_in(const char *s, size_t n, const char *end) {   // in any case; end: lowercase
    const size_t k = strlen(end);
    if (n < k) return 0;
    for (size_t i = 0; i < k; i++)
        if (lower(s[n - k + i]) != end[i]) return 0;
    return 1;
}
// The length of the folder an entry is in, its '/' included.
static size_t folder_len(const char *name) {
    const char *slash = strrchr(name, '/');
    return slash ? (size_t)(slash - name) + 1 : 0;
}

typedef struct { const char *s; size_t n; } Part;   // n bytes of a name
static int part_cmp(const Part *a, const Part *b) {   // in any case
    for (size_t i = 0; i < a->n && i < b->n; i++) {
        const int d = lower((unsigned char)a->s[i]) - lower((unsigned char)b->s[i]);
        if (d) return d;
    }
    return a->n < b->n ? -1 : a->n > b->n;
}
static int part_order(const void *a, const void *b) { return part_cmp(a, b); }
// Whether one of the sorted parts is p, or (below) starts with it.
static int part_has(const Part *v, int n, const Part *p, int below) {
    int lo = 0, hi = n;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (part_cmp(&v[mid], p) < 0) lo = mid + 1;
        else hi = mid;
    }
    if (lo == n || v[lo].n < p->n) return 0;
    const Part head = {v[lo].s, below ? p->n : v[lo].n};
    return !part_cmp(&head, p);
}

// Whether the archive's mod runs a script, by its names, and in which folder that is (*in): 0 none, 1 one, 2 several.
// A main.lua beside a mod.ini, or a .lua or .wasm file beside a mod.json. Its folder is one with files that are installed below it, or one below the folder they were found in; a script mod in a folder beside
// those is left out like any other file. With nothing found every folder counts. As refuse_script_mod in installer/mod_layout.py.
// Sorted, since a hostile archive can have 50,000 of both. Several without the memory for it: nothing is installed unlooked at.
static int script_folder(const ModArchiveList *l, const ModLayout *p, Part *in) {
    int cards = 0, found = 0, nmain = 0, nany = 0;
    for (int i = 0; i < l->n; i++) {
        const char *s = l->entry[i].name;
        cards += ends_in(s, strlen(s), "mod.ini") || ends_in(s, strlen(s), "mod.json");
    }
    if (!cards) return 0;
    const int npicks = p->error ? 0 : p->npicks;
    Part *main_in = calloc((size_t)l->n, sizeof *main_in), *any_in = calloc((size_t)l->n, sizeof *any_in), *pick = calloc((size_t)npicks + 1, sizeof *pick);
    if (!main_in || !any_in || !pick) return free(main_in), free(any_in), free(pick), 2;
    for (int i = 0; i < l->n; i++) {   // the folders with a script in them
        const char *s = l->entry[i].name;
        const size_t n = strlen(s), at = folder_len(s);
        if (l->entry[i].dir) continue;
        if (n - at == 8 && ends_in(s, n, "main.lua")) main_in[nmain++] = (Part){s, at};
        if (ends_in(s, n, ".lua") || ends_in(s, n, ".wasm")) any_in[nany++] = (Part){s, at};
    }
    for (int i = 0; i < npicks; i++) pick[i].s = l->entry[p->picks[i].entry].name, pick[i].n = strlen(pick[i].s);
    qsort(main_in, (size_t)nmain, sizeof *main_in, part_order);
    qsort(any_in, (size_t)nany, sizeof *any_in, part_order);
    qsort(pick, (size_t)npicks, sizeof *pick, part_order);
    const Part top = {p->top, strlen(p->top)};
    for (int i = 0; i < l->n && found < 2; i++) {
        const char *s = l->entry[i].name;
        const size_t n = strlen(s), at = folder_len(s);
        const int ini = n - at == 7 && ends_in(s, n, "mod.ini");
        if (l->entry[i].dir || (!ini && !(n - at == 8 && ends_in(s, n, "mod.json")))) continue;
        const Part folder = {s, at}, head = {s, top.n};
        if (!(ini ? part_has(main_in, nmain, &folder, 0) : part_has(any_in, nany, &folder, 0))) continue;
        if (!(p->error || part_has(pick, npicks, &folder, 1) ||
              (p->how == MOD_LAYOUT_MATCHED && (!top.n || (at > top.n && s[top.n] == '/' && !part_cmp(&head, &top)))))) continue;
        if (!found) *in = folder, found = 1;
        else if (part_cmp(in, &folder)) found = 2;   // a mod.ini and a mod.json in one folder are one mod
    }
    free(main_in), free(any_in), free(pick);
    return found;
}

// A native library: nothing here loads one, so none is installed, wherever the archive has it.
static int native(const char *name) { return ends_in(name, strlen(name), ".dll") || ends_in(name, strlen(name), ".so"); }

// The name in the mod's own folder of a file that only a mod with code has there, or that the library takes beside one (mod_library.c,
// package_name), in the spelling the game opens. 0 for any other.
static int code_name(const char *rel, char out[64]) {
    static const char *const whole[] = {"mod.ini", "info.ini", "LICENSE", "LICENSE.txt"};
    const size_t n = strlen(rel);
    for (size_t i = 0; i < sizeof whole / sizeof *whole; i++)
        if (n == strlen(whole[i]) && mod_root_same(rel, whole[i], n)) return strcpy(out, whole[i]), 1;
    const size_t stem = ends_in(rel, n, ".lua") ? n - 4 : ends_in(rel, n, ".wasm") ? n - 5 : 0;
    if (!stem || n >= 64) return 0;
    for (size_t i = 0; i <= n; i++) out[i] = (char)lower(rel[i]);
    return strspn(out, "abcdefghijklmnopqrstuvwxyz0123456789_-") == stem;
}

// Whether the files of the game are in the same folder of the archive as the script, in (its '/' included): then they are one mod.
static int beside_script(const ModArchiveList *l, const ModLayout *p, const Part *in) {
    if (p->how == MOD_LAYOUT_MATCHED) {
        const size_t n = strlen(p->top);
        const Part head = {in->s, n}, top = {p->top, n};
        return in->n == (n ? n + 1 : 0) && !part_cmp(&head, &top);
    }
    for (int i = 0; i < p->npicks; i++) {
        const char *s = l->entry[p->picks[i].entry].name, *t = p->picks[i].target;
        const Part head = {s, in->n};
        if (strlen(s) < in->n || part_cmp(&head, in)) return 0;
        if (strncmp(t, "romfs/", 6)) continue;
        if (strlen(s) < in->n + 6 || !mod_root_same(s + in->n, "romfs/", 6)) return 0;
        const char *rest = s + in->n + 6;
        const size_t left = strlen(rest), want = strlen(t + 6);
        if (left != want && !(left == want + 4 && mod_root_same(rest, "mod/", 4))) return 0;
    }
    return 1;
}

// The picks anew: without native libraries, and with in, the folder of the mod's script (NULL: it has none), with what such a mod has in
// its own folder. 0 with the layout's error.
static int place_code(ModFile *f, const Part *in) {
    const ModArchiveList *l = &f->list;
    ModLayout *p = &f->layout;
    size_t bytes = 1, at = 0;
    for (int i = 0; i < l->n; i++) bytes += strlen(l->entry[i].name) + 8;
    char *text = malloc(bytes), to[1100], name[64];
    ModArchivePick *picks = malloc((size_t)(l->n ? l->n : 1) * sizeof *picks);
    if (!text || !picks) return free(text), free(picks), p->error = MOD_LAYOUT_NO_MEMORY, 0;
    int n = 0, game = 0, dropped = 0;
    for (int i = 0, k = 0; i < l->n; i++) {   // the picks are in the order of the entries
        const char *s = l->entry[i].name, *t = NULL;
        if (k < p->npicks && p->picks[k].entry == i) t = p->picks[k++].target;
        if (l->entry[i].dir) continue;
        const Part head = {s, in ? in->n : 0};
        if (in && strlen(s) > in->n && !part_cmp(&head, in)) {
            const char *rel = s + in->n;
            if (!strchr(rel, '/') && code_name(rel, name)) t = name, p->what[i] = MOD_LAYOUT_ROOT;
            else if (!t && mod_layout_own_path(rel, to, sizeof to)) t = to, p->what[i] = MOD_LAYOUT_ROOT;
        }
        if (t && native(s) && p->what[i] != MOD_LAYOUT_GAME) t = NULL, dropped = 1, p->what[i] = MOD_LAYOUT_LEFT_OUTSIDE;
        if (!t) continue;
        const size_t len = strlen(t) + 1;
        game += p->what[i] >= MOD_LAYOUT_GAME;
        picks[n++] = (ModArchivePick){i, memcpy(text + at, t, len)};
        at += len;
    }
    free(p->picks), free(p->text);
    p->picks = picks, p->npicks = n, p->text = text;
    memset(p->count, 0, sizeof p->count);
    for (int i = 0; i < l->n; i++) p->count[p->what[i]]++;
    if (dropped && !game && !in && p->how != MOD_LAYOUT_DATA) return p->error = MOD_LAYOUT_NO_FILES, 0;
    return mod_layout_check(p);
}

static int has_target(const ModFile *f, const char *start) {
    for (int i = 0; i < f->layout.npicks; i++)
        if (!strncmp(f->layout.picks[i].target, start, strlen(start))) return 1;
    return 0;
}

// The text of one of the files that are installed, which is unpacked alone for it into the system's temporary folder: NULL with why 0 in *ar
// when it has none or an empty one, else with the archive's error (MOD_AR_LARGE: more than max bytes). Free it.
static char *read_one(const ModFile *f, const char *archive, const char *target, int64_t max, size_t *size, ModArchiveTick tick, void *ctx, ModArchiveError *ar) {
    char tmp[1024], folder[1200], path[1300];
    const ModArchivePick *p = NULL;
    memset(ar, 0, sizeof *ar);
    for (int i = 0; i < f->layout.npicks && !p; i++)
        if (!strcmp(f->layout.picks[i].target, target)) p = &f->layout.picks[i];
    if (!p || !f->list.entry[p->entry].size) return NULL;
    if (f->list.entry[p->entry].size > max) return ar->why = MOD_AR_LARGE, snprintf(ar->detail, sizeof ar->detail, "%s", target), NULL;
    if (!plat_temp_dir(tmp, sizeof tmp)) return ar->why = MOD_AR_WRITE, NULL;
    // named as in mod_oldver.c, which clears old ones, and always a new one: a folder that is there may be another user's, or one that a
    // virus scanner still held when this thread was done with it
    int made = PLAT_FS_EXISTS;
    for (unsigned k = 0; k < 16 && made == PLAT_FS_EXISTS; k++) {
        snprintf(folder, sizeof folder, "%s/xcx-tables-%u-%u", tmp, plat_process_id(), plat_thread_id() + k);
        made = plat_fs_mkdir(folder);
    }
    if (made != PLAT_FS_OK) return ar->why = MOD_AR_WRITE, NULL;
    char *text = NULL;
    uint64_t n = 0;
    snprintf(path, sizeof path, "%s/%s", folder, target);
    if (mod_archive_unpack(archive, &f->list, p, 1, folder, tick, ctx, ar) && !(text = (char *)plat_file_read(path, &n))) ar->why = MOD_AR_MEMORY;
    plat_fs_unlink(path);
    plat_fs_rmdir(folder);
    *size = (size_t)n;
    return text;
}

// The value of a mod.ini's line "id=", as mod_package.c reads it.
static void ini_id(const char *text, size_t size, char out[65]) {
    for (const char *p = text, *end = text + size; p < end;) {
        const char *e = memchr(p, '\n', (size_t)(end - p)), *stop = e ? e : end;
        size_t n = (size_t)(stop - p);
        if (n && p[n - 1] == '\r') n--;
        if (n > 3 && n - 3 < 65 && !memcmp(p, "id=", 3)) memcpy(out, p + 3, n - 3), out[n - 3] = 0;
        p = e ? e + 1 : end;
    }
}

// Whether the id is one of a mod the library or this build has, or of a copy that came from there.
static int reviewed_id(const char *id) {
    if (builtin_mods_ships(id)) return 1;
    ModLibView *v = calloc(1, sizeof *v);
    if (!v) return 1;
    modlib_snapshot(v);
    int yes = listed_id(v, id) != 0;
    for (int i = 0; i < v->count && !yes; i++) {
        const ModLibRow *r = &v->rows[i];
        yes = r->installed && !strcmp(r->id, id) && (r->builtin || r->group[0] || !strcmp(r->source, "library") || !strncmp(r->source, "http", 4));
    }
    free(v);
    return yes;
}

// A mod with code (found: its script is in the archive) gets the id and the kind its own files say, and one whose mod.json names code is one
// whatever the archive has. 0 with *err.
static int take_manifest(ModFile *f, const char *path, int found, ModArchiveTick tick, void *ctx, ModFileError *err) {
    const int ini = has_target(f, "mod.ini");
    ModArchiveError ar;
    size_t n = 0;
    char id[65] = "", *text = read_one(f, path, ini ? "mod.ini" : "mod.json", ini ? 65536 : MOD_LIMIT_JSON_BYTES, &n, tick, ctx, &ar);
    // a mod without a script in it is not held up by a full or locked temporary folder: names_code looks again once it is unpacked
    if (!text && ar.why) return !found && (ar.why == MOD_AR_WRITE || ar.why == MOD_AR_DISK) ? 1 : archive_error(err, ar.why, ar.detail);
    const int script = ini || (text && json_names_script(text, n));
    if (!found && !script && !(text && json_names_module(text, n))) return free(text), 1;
    if (text && ini) ini_id(text, n, id);
    else if (text) json_copy(text, n, "id", id, sizeof id);
    free(text);   // below: a larger mod.json runs no script (mod_library.c, script_mod)
    if (script && n <= 65536 && !has_target(f, "romfs/")) strcpy(f->row.kind, "lua");
    f->code = 1;
    if (!mod_read_id_ok(id) || wrapper(id)) return 1;   // none, or one no mod can have: its page says what is wrong with it
    if (reviewed_id(id)) return snprintf(err->detail, sizeof err->detail, "%s", id), err->other = MOD_FILE_ID_TAKEN, 0;
    memcpy(f->code_id, id, sizeof f->code_id), memcpy(f->row.id, id, sizeof id);
    return 1;
}

// The layout has the mod's script in the folder in: its files go along. 0 with *err.
static int take_code(ModFile *f, const char *path, const Part *in, ModArchiveTick tick, void *ctx, ModFileError *err) {
    ModLayout *p = &f->layout;
    if (p->error) p->error = 0, p->detail[0] = 0, p->how = MOD_LAYOUT_DATA;   // no files of the game: the script is all of it
    else if (!beside_script(&f->list, p, in)) return err->other = MOD_FILE_SCRIPT, 0;
    if (!place_code(f, in)) {
        err->layout = p->error;
        memcpy(err->detail, p->detail, sizeof err->detail);
        return 0;
    }
    const int ini = has_target(f, "mod.ini");
    // such a mod is switched as a script or, with romfs/, as files for the game: never both (mod_library.c, scan_entry, set_enabled_now)
    static const char *const for_game[] = {"romfs/", "variants/", "minimap/", "mapscreen/", "collectopedia/"};
    for (size_t i = 0; ini && i < sizeof for_game / sizeof *for_game; i++)
        if (has_target(f, for_game[i])) return err->other = MOD_FILE_SCRIPT_INI, 0;
    return take_manifest(f, path, 1, tick, ctx, err);
}

// The list and layout of the archive at path, which is f's file or a copy of it.
static int read_archive(ModFile *f, const char *path, const char *top, ModArchiveTick tick, void *ctx, ModFileError *err) {
    ModArchiveError ar;
    char pick[1024];
    if (top) snprintf(pick, sizeof pick, "%s", top);   // it may be one of the choices that are freed here
    memset(err, 0, sizeof *err);
    mod_archive_list_free(&f->list);
    mod_layout_free(&f->layout);
    memset(&f->list, 0, sizeof f->list);
    f->read = f->picked = 0, f->unpacked = 0;
    f->code = 0, f->code_id[0] = 0;
    if (!f->sha256[0]) strcpy(f->row.kind, "romfs");
    if (f->game_files) {
        snprintf(err->detail, sizeof err->detail, "%s", f->row.name);
        return err->other = MOD_FILE_LISTED, 0;
    }
    if (!rom_archive_ready()) return err->other = MOD_FILE_NO_GAME, 0;
    if (!mod_archive_list(path, &f->list, tick, ctx, &ar)) {
        memset(&f->list, 0, sizeof f->list);
        return archive_error(err, ar.why, ar.detail);
    }
    const ModLayoutGame game = {game_has, NULL};
    const int planned = mod_layout_plan(&f->list, &game, top ? pick : NULL, &f->layout);
    Part in = {0};
    const int script = planned || f->layout.error == MOD_LAYOUT_NO_FILES ? script_folder(&f->list, &f->layout, &in) : 0;
    if (script) {
        // the library's own file too: its list doesn't say what is in it, and the mod would pass for one that was read
        if (f->sha256[0]) return err->other = MOD_FILE_SCRIPT_LISTED, 0;
        if (script > 1) return err->other = MOD_FILE_SCRIPT, 0;
        if (!take_code(f, path, &in, tick, ctx, err)) return 0;
    } else if (!planned || !place_code(f, NULL)) {
        err->layout = f->layout.error;
        memcpy(err->detail, f->layout.detail, sizeof err->detail);
        return 0;
    } else if (!f->sha256[0] && has_target(f, "mod.json") && !take_manifest(f, path, 0, tick, ctx, err)) return 0;
    for (int i = 0; i < f->layout.npicks; i++) f->unpacked += (uint64_t)f->list.entry[f->layout.picks[i].entry].size;
    f->picked = top != NULL;
    return f->read = 1;
}

int mod_file_read(ModFile *f, const char *top, ModArchiveTick tick, void *ctx, ModFileError *err) {
    return read_archive(f, f->path, top, tick, ctx, err);
}

void mod_file_free(ModFile *f) {
    mod_archive_list_free(&f->list);
    mod_layout_free(&f->layout);
    memset(&f->list, 0, sizeof f->list);
    f->read = 0;
}

void mod_file_forget(ModFile *f) {
    char top[sizeof f->layout.top];
    memcpy(top, f->layout.top, sizeof top);
    mod_file_free(f);
    memcpy(f->layout.top, top, sizeof top);
}

// ---- another version of a mod that is here

#define NAMES_DEPTH 128   // folders in folders: as many as an archive may have (mod_layout.c)
typedef struct { char **at; int n, cap, bad, depth; size_t base; char path[4400]; } Names;

static int name_add(Names *l, const char *s) {
    if (l->n == l->cap) {
        const int cap = l->cap ? 2 * l->cap : 256;
        char **more = realloc(l->at, (size_t)cap * sizeof *more);
        if (!more) return l->bad = 1, 0;
        l->at = more, l->cap = cap;
    }
    char *k = strdup(s);
    if (!k) return l->bad = 1, 0;
    for (char *c = k; *c; c++) *c = *c >= 'A' && *c <= 'Z' ? (char)(*c + 32) : *c;
    l->at[l->n++] = k;
    return 1;
}

static int name_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Names *l = ctx;
    const size_t len = strlen(l->path), n = strlen(name);
    if (len + n + 2 > sizeof l->path || l->n >= MOD_ARCHIVE_ENTRIES) return l->bad = 1, 0;
    l->path[len] = '/';
    memcpy(l->path + len + 1, name, n + 1);
    if (kind == PLAT_FS_DIR && l->depth < NAMES_DEPTH) {
        l->depth++;
        plat_fs_list(l->path, name_entry, l);
        l->depth--;
    } else if (kind == PLAT_FS_FILE) name_add(l, l->path + l->base);
    l->path[len] = 0;
    return !l->bad;
}

static int name_order(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void names_free(Names *l) {
    for (int i = 0; i < l->n; i++) free(l->at[i]);
    free(l->at);
}

// How many of the game's files the mod in the folder of id has in common with the file (mine, sorted): 2 half or more of the one with
// fewer, 1 some, 0 none.
static int same_files(const Names *mine, const char *id) {
    Names *l = calloc(1, sizeof *l);
    if (!l) return 0;
    const int len = snprintf(l->path, sizeof l->path, "%s/%s/romfs", romfs_mods_dir(), id);
    if (len < 0 || len >= (int)sizeof l->path) return free(l), 0;
    l->base = (size_t)len - 5;   // names start with "romfs/"
    plat_fs_list(l->path, name_entry, l);
    int both = 0;
    for (int i = 0; i < l->n; i++) both += bsearch(&l->at[i], mine->at, (size_t)mine->n, sizeof *mine->at, name_order) != NULL;
    const int fewer = l->n < mine->n ? l->n : mine->n, same = l->bad || !both ? 0 : both * 2 >= fewer ? 2 : 1;
    names_free(l);
    free(l);
    return same;
}

// Who a mod.json says it is; name "" when it doesn't.
typedef struct { char name[96], author[96]; } Identity;
static void identity(ModDoc *d, Identity *who) {   // frees d
    memset(who, 0, sizeof *who);
    const ModValue *root = mod_doc_root(d);
    const char *name = mod_value_text(mod_value_get(root, "name")), *author = mod_value_text(mod_value_get(root, "author"));
    if (!author) author = mod_value_text(mod_value_get(mod_value_get(root, "card"), "author"));
    if (name) snprintf(who->name, sizeof who->name, "%s", name);
    if (author) snprintf(who->author, sizeof who->author, "%s", author);
    mod_doc_free(d);
}
static void file_identity(const ModFile *f, Identity *who, ModArchiveTick tick, void *ctx) {   // the file's own
    ModArchiveError err;
    size_t n = 0;
    char *text = read_one(f, f->path, "mod.json", (int64_t)MOD_READ_SHARED.bytes, &n, tick, ctx, &err);
    identity(text ? mod_doc_parse(text, n, &MOD_READ_SHARED, NULL, NULL) : NULL, who);
    free(text);
}
static int same_mod_json(const Identity *mine, const char *id) {
    char path[4400];
    Identity here;
    if (!mine->name[0]) return 0;
    snprintf(path, sizeof path, "%s/%s/mod.json", romfs_mods_dir(), id);
    identity(mod_doc_read(path, &MOD_READ_SHARED, NULL, NULL), &here);
    return !strcmp(mine->name, here.name) && !strcmp(mine->author, here.author);
}

// A mod the player installed from a file or put here by hand: not one of ours, of the library's, or a part of one, nor one whose id is now
// the library's.
static int outside(const ModLibRow *r) {
    return r->installed && !r->builtin && !r->in_library && !r->id_listed && !r->group[0] && strcmp(r->source, "library") &&
           strncmp(r->source, "http", 4);
}

void mod_file_twins(ModFile *f, ModArchiveTick tick, void *ctx) {
    f->ntwins = f->replaces = 0, f->beside[0] = f->takes[0] = 0;
    f->row.same_mod = 0;
    if (!f->read || f->sha256[0]) return;
    ModLibView *v = calloc(1, sizeof *v);
    ModName *mine = malloc(2 * sizeof *mine), *here = mine + 1;
    if (!v || !mine) return free(v), free(mine);
    modlib_snapshot(v);
    Names files = {0};
    int own_word = 0, asked = 0, sure = -1, nsure = 0;
    for (int i = 0; i < f->layout.npicks; i++) {
        const char *t = f->layout.picks[i].target;
        if (!strncmp(t, "romfs/", 6)) name_add(&files, t);
        own_word |= !strcmp(t, "mod.json") || !strcmp(t, "mod.ini");
    }
    if (files.n) qsort(files.at, (size_t)files.n, sizeof *files.at, name_order);
    mod_name_read(f->row.name, mine);
    if (!own_word) snprintf(f->row.version, sizeof f->row.version, "%s", mine->version);   // else the mod says it itself
    Identity who;
    for (int i = 0; i < v->count; i++) {
        const ModLibRow *r = &v->rows[i];
        const int same_name = !strcmp(r->name, f->row.name);
        if (!r->installed) continue;
        mod_name_read(r->name, here);
        if (f->code_id[0]) {   // its id says which one it is, and no other will do
            if (!strcmp(r->id, f->code_id)) {
                f->replaces = 1, snprintf(f->takes, sizeof f->takes, "%s", r->name);
                f->row.same_mod = same_name || (mine->stem[0] && !strcmp(here->stem, mine->stem));   // else the library asks as well
            } else if (same_name && !f->beside[0]) snprintf(f->beside, sizeof f->beside, "%s", r->name);
            continue;
        }
        if (!same_name && (!mine->stem[0] || strcmp(here->stem, mine->stem))) continue;
        const int share = outside(r) && files.n && !files.bad ? same_files(&files, r->id) : 0;
        if (same_name && outside(r)) {
            if (share < 2 && !asked++) file_identity(f, &who, tick, ctx);
            if (share == 2 || same_mod_json(&who, r->id)) sure = i, nsure++;
            else if (!share && !f->beside[0]) snprintf(f->beside, sizeof f->beside, "%s", r->name);
        } else if (share < 2 && !f->beside[0]) snprintf(f->beside, sizeof f->beside, "%s", r->name);
        if (share < (same_name ? 1 : 2) && sure != i) continue;
        if (f->ntwins == MOD_FILE_TWINS) continue;
        ModFileTwin *t = &f->twin[f->ntwins++];
        snprintf(t->id, sizeof t->id, "%s", r->id), snprintf(t->name, sizeof t->name, "%s", r->name);
        t->order = mod_name_order(mine, here);
    }
    if (nsure == 1) f->ntwins = 0, f->replaces = 1, f->beside[0] = 0, snprintf(f->row.id, sizeof f->row.id, "%s", v->rows[sure].id);
    else if (!f->code_id[0]) own_id(f, v, NULL, NULL);
    names_free(&files);
    free(mine);
    free(v);
}

void mod_file_is_twin(ModFile *f, int i) {
    if (i < 0 || i >= f->ntwins) return;
    snprintf(f->row.id, sizeof f->row.id, "%s", f->twin[i].id);
    f->row.same_mod = f->replaces = 1;
}

// ---- the install

typedef struct {
    int serial, n;
    int at;                 // the file that failed, -1 none
    ModFileError err;
    uint64_t base, total;   // progress: what is behind this step, and all of the mod
    ModFile file[];
} Install;
static Install *now;        // under now_lock; its files are the library thread's while the set runs
static PlatMutex now_lock = PLAT_MUTEX_INIT;

static int going(uint64_t done, void *ctx) {
    const Install *in = ctx;
    modlib_progress(in->base + done > in->total ? in->total : in->base + done, in->total);
    return !modlib_stopping();
}

// Whether the mod.json that was unpacked names a script, a module that draws or a page: they run from the mod's folder, whatever their
// files are called and whether the archive has them.
static int names_code(const char *staged, ModFileError *err) {
    char path[4400];
    snprintf(path, sizeof path, "%s/mod.json", staged);
    const int64_t size = plat_file_size(path);
    if (size <= 0) return 0;
    if (size > MOD_LIMIT_JSON_BYTES) return archive_error(err, MOD_AR_LARGE, "mod.json"), 1;
    uint64_t n = 0;
    char *text = (char *)plat_file_read(path, &n);
    const int yes = !text || json_names_script(text, (size_t)n) || json_names_module(text, (size_t)n);
    free(text);
    return yes;
}

// Whether the library has the file as only the game files of a mod. Asked again here: whoever queued it may not have kept what mod_file_know said.
static int only_game_files(const ModFile *f) {
    ModLibListed *all = calloc(MODLIB_LISTED, sizeof *all);
    const int n = all ? modlib_listed(f->row.id, (uint64_t)f->size, all, MODLIB_LISTED) : 0;
    int yes = f->game_files;
    for (int i = 0; i < n; i++) yes |= all[i].game_files && !strcmp(all[i].sha256, f->sha256);
    free(all);
    return yes;
}

static int fill_file(Install *in, ModFile *f, const char *staged, ModFileError *err) {
    ModArchiveError ar;
    char copy[4300], sha[65];
    const char *from = f->path;
    int64_t size = 0, mtime = 0;
    if (f->row.unmet[0]) return err->other = MOD_FILE_NEEDS_GAME, 0;
    in->base = 0;
    in->total = (uint64_t)f->size + (f->read ? f->unpacked : (uint64_t)f->size);
    snprintf(copy, sizeof copy, "%s.zip", staged);   // whatever it is: the name the library's clean-up knows
    if (f->sha256[0] && only_game_files(f)) {
        snprintf(err->detail, sizeof err->detail, "%s", f->row.name);
        return err->other = MOD_FILE_LISTED, 0;
    }
    if (f->sha256[0]) {   // copied and the copy hashed, so that what is unpacked is what the library lists
        if (!plat_file_stat(f->path, &size, &mtime)) return archive_error(err, MOD_AR_OPEN, "");
        if (size != f->size) return err->other = MOD_FILE_NOT_IT, 0;
        const int64_t left = plat_disk_free(staged);
        if (left >= 0 && (uint64_t)left < (uint64_t)size + MOD_ARCHIVE_DISK_LEFT) return archive_error(err, MOD_AR_DISK, "");
        plat_fs_unlink(copy);
        const int why = hash_file(f->path, copy, (uint64_t)size, sha, going, in);
        if (why && why != MOD_AR_CHANGED) return archive_error(err, why, "");
        if (why || strcmp(sha, f->sha256)) return err->other = MOD_FILE_NOT_IT, 0;
        from = copy;
        in->base = (uint64_t)size;
    } else if (!f->read && f->mtime && (!plat_file_stat(f->path, &size, &mtime) || size != f->size || mtime != f->mtime)) {
        return archive_error(err, MOD_AR_CHANGED, "");   // the player said yes to what it held then
    }
    char top[1024], id[65];
    snprintf(top, sizeof top, "%s", f->layout.top);
    memcpy(id, f->row.id, sizeof id);   // what the library was told
    if ((from == copy || !f->read) && !read_archive(f, from, f->picked ? top : NULL, going, in, err)) return 0;
    in->total = in->base + f->unpacked;
    if (f->code && !f->code_yes) return err->other = MOD_FILE_SCRIPT, 0;
    if (strcmp(id, f->row.id)) return archive_error(err, MOD_AR_CHANGED, "");
    if (f->code && reviewed_id(f->row.id)) {   // the library's list may have come since the question
        snprintf(err->detail, sizeof err->detail, "%s", f->row.id);
        return err->other = MOD_FILE_ID_TAKEN, 0;
    }
    if (!mod_archive_unpack(from, &f->list, f->layout.picks, f->layout.npicks, staged, going, in, &ar))
        return archive_error(err, ar.why, ar.detail);
    if (!names_code(staged, err) || (f->code && f->code_yes)) return !err->archive;
    if (f->sha256[0]) return err->other = MOD_FILE_SCRIPT_LISTED, 0;
    return archive_error(err, MOD_AR_WRITE, "");   // not asked about: its mod.json could not be unpacked for a look (take_manifest)
}

static const char *fill(void *ctx, int i, const char *staged, int *why) {
    Install *in = ctx;
    ModFileError err = {0};
    char copy[4300];
    const int ok = fill_file(in, &in->file[i], staged, &err);
    snprintf(copy, sizeof copy, "%s.zip", staged);
    plat_fs_unlink(copy);
    if (ok) return NULL;
    plat_mutex_lock(&now_lock);
    in->at = i, in->err = err;
    plat_mutex_unlock(&now_lock);
    *why = library_why(&err);
    return mod_file_error_text(&err);
}

static void install_free(Install *in) {
    for (int i = 0; in && i < in->n; i++) mod_file_free(&in->file[i]);
    free(in);
}

int mod_files_install(ModFile *files, int n) {
    if (n < 1 || n > MODLIB_SET_MAX) return 0;
    Install *in = calloc(1, sizeof *in + (size_t)n * sizeof *in->file);
    ModLibRow *rows = calloc((size_t)n, sizeof *rows);
    unsigned char twice[MODLIB_SET_MAX] = {0};
    int serial = 0;
    if (in && rows) {
        in->at = -1;
        for (int i = 0; i < n; i++) {
            for (int k = 0; k < in->n; k++) twice[i] |= !strcmp(in->file[k].row.id, files[i].row.id);
            if (twice[i]) continue;
            rows[in->n] = files[i].row;
            rows[in->n].code_yes = files[i].code && files[i].code_yes;
            rows[in->n].size = files[i].read ? files[i].unpacked : (uint64_t)files[i].size;
            if (files[i].sha256[0]) rows[in->n].size += (uint64_t)files[i].size;   // the copy
            in->file[in->n++] = files[i];
        }
        // The library's thread may call fill before this returns: it only needs in.
        plat_mutex_lock(&now_lock);
        if ((serial = modlib_install_files(rows, in->n, fill, in))) {
            in->serial = serial;
            install_free(now);   // the set before is over: the library takes a new one only then
            now = in;
        }
        plat_mutex_unlock(&now_lock);
    }
    free(rows);
    if (!serial) return free(in), 0;
    for (int i = 0; i < n; i++) {   // moved, or not needed
        if (twice[i]) mod_file_free(&files[i]);
        memset(&files[i].list, 0, sizeof files[i].list);
        memset(&files[i].layout, 0, offsetof(ModLayout, top));   // the picked version stays, for another try
        files[i].layout.matched = files[i].layout.npicks = 0;
        files[i].layout.what = NULL, files[i].layout.picks = NULL, files[i].layout.text = NULL;
        files[i].read = 0;
    }
    return serial;
}

int mod_files_failed(ModFileError *err, char name[96]) {
    plat_mutex_lock(&now_lock);
    const int failed = now && now->at >= 0;
    if (failed) *err = now->err, memcpy(name, now->file[now->at].row.name, 96);
    plat_mutex_unlock(&now_lock);
    return failed;
}

void mod_files_tidy(void) {
    ModLibSetStatus *s = malloc(sizeof *s);
    if (!s) return;
    plat_mutex_lock(&now_lock);
    modlib_set_status(s);   // under the lock: an older answer could be from before this install
    // our set has ended for good, or another one has taken its place; one that asks or runs still needs its files
    if (now && (s->serial != now->serial || s->state == MODLIB_SET_DONE || s->state == MODLIB_SET_FAILED || s->state == MODLIB_SET_STOPPED))
        for (int i = 0; i < now->n; i++) mod_file_free(&now->file[i]);
    plat_mutex_unlock(&now_lock);
    free(s);
}
