// Texts from a mod's folder (folder_text.h, docs/mod-folders.md).
//
// Each language of a list is read once into an array of finished texts and kept for the run, so a pointer given out stays
// good and switching back to a language reads nothing. What folder_text answers from is a second array, made from the
// player's language and English and published with one store: a reader on another thread has the old array or the new one,
// both complete. Everything but folder_text runs under one lock.
//
// The game's words are read from the text tables the game itself has loaded, so a mod that changes them counts too. They
// aren't there yet when a feature loads its texts at boot: the English of words.json stands in, the word is noted, and
// folder_texts_poll reads it later and makes the texts again.
#include "folder_text.h"
#include "cfg.h"
#include "folder_json.h"
#include "host.h"
#include "mod_text.h"
#include "ov.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "ui_text.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const char rt_game_name[];
#ifndef FOLDER_TEXT_MAIN   // tests/folder_text_check.c puts the game's memory where it can
#define FOLDER_TEXT_MAIN 0x7000000000ull
#endif

enum {
    FILE_MAX = 256 * 1024,   // a language's file, or words.json
    TEXTS_MAX = 4096,        // texts in a file
    TEXT_MAX = 2048,         // bytes of a text, before and after its words are filled in
    WORDS_MAX = 256,         // words in words.json
    WORD_MAX = 128,          // bytes of a word
    NAME_MAX_ = 64, LANG_MAX = 8,
};

static PlatMutex lock;
static uint32_t version_;

// ---- the languages

static const char *known_lang(const char *lang) {   // one of docs/mod-folders.md's, as our own string; else NULL
    static const char *const known[] = {"en", "ja", "fr", "de", "it", "es", "ko", "zh-Hans", "zh-Hant"};
    for (size_t i = 0; lang && i < sizeof known / sizeof *known; i++)
        if (!strcmp(lang, known[i])) return known[i];
    return NULL;
}

static const char *game_lang(void) {   // the language the game reads its text in: Dutch and Portuguese read the Spanish
    const char *code = ov_language(), *lang = code ? ui_text_lang(code) : "en";
    if (!strcmp(lang, "nl") || !strcmp(lang, "pt")) lang = "es";
    lang = known_lang(lang);
    return lang ? lang : "en";
}

static const char *place_lang(int place) {
    const char *lang = place == FOLDER_TEXT_MENU ? known_lang(menu_lang()) : game_lang();
    return lang ? lang : "en";
}

// ---- the game's words

// The game keeps the text it started with, also when its language is changed in the menu (that waits for a restart). So its
// words are in the language of the start (folder_texts_start), and other languages' texts take the English of words.json.
static const char *words_lang;
static const char *lang_of_words(void) { return words_lang ? words_lang : (words_lang = game_lang()); }
void folder_texts_start(void) {
    plat_mutex_lock(&lock);
    lang_of_words();
    plat_mutex_unlock(&lock);
}

typedef struct GameWord {
    struct GameWord *next;
    uint32_t table, row;
    int asked;    // 0: not read yet
    char *text;   // NULL: not there
} GameWord;
static GameWord *game_words;
static int words_wanted;        // a word waits to be read
static uint32_t words_state;    // changes when words were read

static int readable(uint64_t at, uint64_t n) { return at && plat_mem_readable(at, n); }

// The game's loaded table: three times {count, pointer to {first, last} of 16-byte (name hash, table) pairs}, as in
// tutorials.c. This runs on the thread that presents too, so nothing is taken for granted.
static uint64_t loaded_table(uint32_t hash) {
    const uint64_t lists = FOLDER_TEXT_MAIN + 0x2705c80;
    if (!readable(lists, 48)) return 0;
    for (uint64_t l = lists; l < lists + 48; l += 16) {
        const uint64_t list = LD64(l) ? LD64(l + 8) : 0;
        if (!readable(list, 16)) continue;
        const uint64_t first = LD64(list), last = LD64(list + 8);
        if (last <= first || last - first > 16 * 4096 || !readable(first, last - first)) continue;
        for (uint64_t p = first; p + 16 <= last; p += 16)
            if (LD32(p) == hash) return LD64(p + 8);
    }
    return 0;
}

// A row's text without its markup ("[ST:space ]" and the like), control characters and outer spaces.
static size_t clean(char *out, const char *s, size_t n) {
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        const char *close = s[i] == '[' ? memchr(s + i, ']', n - i) : NULL;
        if (close) i = (size_t)(close - s);
        else if ((unsigned char)s[i] >= 0x20 && s[i] != 0x7f && (k || s[i] != ' ')) out[k++] = s[i];
    }
    while (k && out[k - 1] == ' ') k--;
    out[k] = 0;
    return k;
}

// The word at a row of one of the game's text tables: -1 while the table isn't loaded, 0 when it isn't there.
static int table_word(uint32_t hash, uint32_t row, char out[WORD_MAX]) {
    static const uint8_t size[14] = {0, 1, 2, 4, 1, 2, 4, 4, 4, 4, 1, 4, 1, 2};
    const uint64_t t = loaded_table(hash);
    if (!readable(t, 48) || LD32(t) != 0x54414442) return -1;   // "BDAT"
    const uint32_t cols = LD32(t + 8), rows = LD32(t + 12), r = row - LD32(t + 16), co = LD32(t + 24), ro = LD32(t + 32),
                   len = LD32(t + 36), so = LD32(t + 40), sl = LD32(t + 44);
    const uint64_t end = (uint64_t)so + sl;
    if (r >= rows || cols > 64 || co + 3ull * cols > end || ro + (uint64_t)rows * len > end || end > 64u << 20 || !readable(t, end)) return 0;
    uint32_t off = 0;
    for (uint32_t c = 0; c < cols; c++) {
        const uint64_t col = t + co + 3 * (uint64_t)c;
        const uint32_t type = LD8(col), name = LD8(col + 1) | (uint32_t)LD8(col + 2) << 8;
        if (type >= 14 || (uint64_t)name + 4 > sl) return 0;
        if (LD32(t + so + name) == 0xDBAF43F0u) {   // the text column's name hash
            if (type != 7 || off + 4 > len) return 0;
            const uint32_t at = LD32(t + ro + (uint64_t)r * len + off);
            if (at >= sl) return 0;
            const char *s = (const char *)(uintptr_t)(t + so + at);
            const size_t n = strnlen(s, sl - at);
            return n < WORD_MAX && clean(out, s, n) && mod_text_valid(out, strlen(out));
        }
        off += size[type];
    }
    return 0;
}

// The word, NULL when it isn't read yet or not there: the caller shows the English.
static const char *game_word(uint32_t table, uint32_t row) {
    for (GameWord *w = game_words; w; w = w->next)
        if (w->table == table && w->row == row) return w->text;
    GameWord *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    w->table = table, w->row = row, w->next = game_words, game_words = w;
    __atomic_store_n(&words_wanted, 1, __ATOMIC_RELEASE);
    return NULL;
}

static int words_read(void) {   // 1 when any was
    if (strcmp(rt_game_name, "2.0.0")) {   // the address of the lists is that build's
        __atomic_store_n(&words_wanted, 0, __ATOMIC_RELAXED);
        return 0;
    }
    int left = 0, read = 0;
    for (GameWord *w = game_words; w; w = w->next) {
        char text[WORD_MAX];
        if (w->asked) continue;
        const int r = table_word(w->table, w->row, text);
        if (r < 0) {
            left = 1;
            continue;
        }
        w->asked = 1;
        if (r && (w->text = strdup(text))) read = 1;
        else rt_log("folder text: the game has no word at %08X row %u; English", w->table, w->row);
    }
    __atomic_store_n(&words_wanted, left, __ATOMIC_RELAXED);
    words_state += (uint32_t)read;
    return read;
}

// ---- a language's file

typedef struct { char name[32], en[WORD_MAX]; uint32_t table, row; } Word;
typedef struct { Word *w; int n; } Words;

static char *read_file(const FolderTexts *t, const char *file, size_t *size) {
    const char *mods = romfs_mods_dir();
    char path[PLAT_PATH_MAX];
    const int w = mods ? snprintf(path, sizeof path, "%s/%s/text/%s.json", mods, t->mod, file) : -1;
    if (w < 0 || (size_t)w >= sizeof path) return NULL;
    const int64_t have = plat_file_size(path);
    if (have <= 0) return NULL;
    if (have > FILE_MAX) {
        rt_log("folder text: %s/text/%s.json is over %d KB: not used", t->mod, file, FILE_MAX / 1024);
        return NULL;
    }
    uint64_t n = 0;
    char *s = (char *)plat_file_read(path, &n);
    *size = (size_t)n;
    return s;
}

static int hash_ok(const char *s, uint32_t *v) {
    if (strlen(s) != 8 || strspn(s, "0123456789ABCDEF") != 8) return 0;
    *v = (uint32_t)strtoul(s, NULL, 16);
    return 1;
}

// A word's name: capitals, digits and '_', as tools/check_mod_folders.py has it. Nothing else, so a word never takes the place
// of a conversion ("{%s}").
static int word_name_ok(const char *s) {
    const size_t n = strlen(s);
    return n && n < sizeof ((Word *)0)->name && s[strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")] == 0;
}

static Words read_words(const FolderTexts *t) {
    Words ws = {calloc(WORDS_MAX, sizeof(Word)), 0};
    size_t size = 0;
    char *s = ws.w ? read_file(t, "words", &size) : NULL, key[NAME_MAX_];
    if (!s) return ws;
    long format = 0;
    FolderJson j = folder_json(s, size);
    for (folder_json_open(&j, '{'); folder_json_member(&j, key, sizeof key);) {
        if (!strcmp(key, "format")) folder_json_int(&j, &format);
        else if (strcmp(key, "words")) folder_json_skip(&j);
        else if (folder_json_opens(&j, '{'))
            while (folder_json_member(&j, key, sizeof key)) {
                Word w = {0};
                const int named = word_name_ok(key);
                char table[16] = "";
                long row = -1;
                snprintf(w.name, sizeof w.name, "%.31s", key);
                if (folder_json_opens(&j, '{'))
                    while (folder_json_member(&j, key, sizeof key)) {
                        if (!strcmp(key, "table")) folder_json_string(&j, table, sizeof table);
                        else if (!strcmp(key, "row")) folder_json_int(&j, &row);
                        else if (!strcmp(key, "en")) folder_json_string(&j, w.en, sizeof w.en);
                        else folder_json_skip(&j);
                    }
                w.row = (uint32_t)row;
                if (named && w.en[0] && mod_text_valid(w.en, strlen(w.en)) && row >= 0 && hash_ok(table, &w.table) && ws.n < WORDS_MAX)
                    ws.w[ws.n++] = w;
                else if (!j.bad) rt_log("folder text: %s/text/words.json: {%s} can't be used", t->mod, w.name);
            }
    }
    if (!folder_json_end(&j) || format != 1) {
        rt_log("folder text: %s/text/words.json can't be read (JSON, \"format\": 1)", t->mod);
        ws.n = 0;
    }
    free(s);
    return ws;
}

static int text_ok(const char *s) {   // UTF-8 without control characters but line ends
    for (const char *e; *s; s = *e ? e + 1 : e) {
        e = s + strcspn(s, "\n");
        if (!mod_text_valid(s, (size_t)(e - s))) return 0;
    }
    return 1;
}

// The length of the conversion at s, which is at its '%'; 2 for "%%", 0 for anything the texts don't use ('*' and 'n' among
// it). As tools/check_mod_folders.py.
static size_t conversion(const char *s) {
    if (s[1] == '%') return 2;
    const char *p = s + 1;
    p += strspn(p, "-+ #0");
    p += strspn(p, "0123456789");
    if (*p == '.') {
        const size_t digits = strspn(p + 1, "0123456789");
        if (!digits) return 0;
        p += 1 + digits;
    }
    if (*p == 'h') p += p[1] == 'h' ? 2 : 1;
    else if (*p == 'l') p += p[1] == 'l' ? 2 : 1;
    else if (*p == 'z') p++;
    return *p && strchr("diuxXcsfeg", *p) ? (size_t)(p + 1 - s) : 0;
}

static int format_ok(const char *s, const char *args) {   // s has exactly the conversions of args, in its order
    while ((s = strchr(s, '%'))) {
        const size_t n = conversion(s);
        if (!n) return 0;
        if (n != 2 || s[1] != '%') {
            args += strspn(args, " ");
            if (strncmp(s, args, n) || (args[n] && args[n] != ' ')) return 0;
            args += n;
        }
        s += n;
    }
    return !args[strspn(args, " ")];
}

// s with its {WORDS} and buttons filled in, NULL when it gets too long. In a format a word's percent sign is doubled.
static char *fill(const FolderTexts *t, const char *file, const char *s, int format, const Words *ws, int ours, int *has_words) {
    static const char *const button[] = {"BTN_A", "BTN_Y", "BTN_PLUS", "BTN_MINUS"};   // the bytes 1 to 4
    char out[TEXT_MAX];
    size_t n = 0;
    while (*s) {
        const size_t len = *s == '{' ? strcspn(s, "}") : 0;
        const char *put = NULL;
        char one[2] = {*s, 0};
        if (len && s[len]) {
            for (int b = 0; b < 4 && !put; b++)
                if (strlen(button[b]) == len - 1 && !memcmp(s + 1, button[b], len - 1)) one[0] = (char)(b + 1), put = one;
            for (int k = 0; k < ws->n && !put; k++)
                if (strlen(ws->w[k].name) == len - 1 && !memcmp(s + 1, ws->w[k].name, len - 1)) {
                    *has_words = 1;
                    put = ours ? game_word(ws->w[k].table, ws->w[k].row) : NULL;
                    if (!put) put = ws->w[k].en;
                }
            if (!put) rt_log("folder text: %s/text/%s.json: %.*s is not in words.json", t->mod, file, (int)len + 1, s);
        }
        s += put ? len + 1 : 1;
        for (const char *p = put ? put : one; *p; p++) {
            if (n + 3 > sizeof out) return NULL;
            out[n++] = *p;
            if (*p == '%' && format && put) out[n++] = '%';
        }
    }
    out[n] = 0;
    return strdup(out);
}

// The texts of a list in one language, NULL for each the file doesn't have.
typedef struct Loaded {
    struct Loaded *next;
    const FolderTexts *t;
    const char *lang;
    int ours;            // the game's words are this language's
    int has_words;       // ... and the texts use some, so they are made again when more could be read
    uint32_t words;      // words_state they were made with
    int there;           // the file was there and good
    int said;            // the fall back to English was logged
    const char **text;
    const struct Loaded *en;   // the English `now` was made with
    const char *const *now;
} Loaded;
static Loaded *loaded;

static void read_texts(Loaded *l) {
    const FolderTexts *t = l->t;
    size_t size = 0;
    char *s = read_file(t, l->lang, &size), key[NAME_MAX_];
    char *text = s ? malloc(TEXT_MAX) : NULL, **raw = s ? calloc((size_t)t->n + 1, sizeof *raw) : NULL;
    if (!s || !text || !raw) goto out;
    long format = 0;
    int count = 0;
    FolderJson j = folder_json(s, size);
    for (folder_json_open(&j, '{'); folder_json_member(&j, key, sizeof key);) {
        if (!strcmp(key, "format")) folder_json_int(&j, &format);
        else if (strcmp(key, "texts")) folder_json_skip(&j);
        else if (folder_json_opens(&j, '{'))
            while (folder_json_member(&j, key, sizeof key) && ++count <= TEXTS_MAX) {
                const int good = folder_json_string(&j, text, TEXT_MAX) && *text && text_ok(text);
                for (int i = 0; i < t->n; i++) {
                    if (!t->use[i].name || raw[i] || strcmp(t->use[i].name, key)) continue;
                    if (!good) rt_log("folder text: %s/text/%s.json: \"%s\" is no text that can be shown", t->mod, l->lang, key);
                    else if (t->use[i].args && !format_ok(text, t->use[i].args))
                        rt_log("folder text: %s/text/%s.json: \"%s\" has other %% parts than \"%s\": not used", t->mod, l->lang, key,
                               t->use[i].args);
                    else raw[i] = strdup(text);
                }
            }
    }
    if (!folder_json_end(&j) || format != 1 || count > TEXTS_MAX) {
        rt_log("folder text: %s/text/%s.json can't be read (JSON, \"format\": 1, %d texts at most): not used", t->mod, l->lang, TEXTS_MAX);
        goto out;
    }
    l->there = 1;
    Words ws = read_words(t);
    for (int i = 0; i < t->n; i++) {
        if (!raw[i]) continue;
        l->text[i] = fill(t, l->lang, raw[i], t->use[i].args != NULL, &ws, l->ours, &l->has_words);
        if (!l->text[i]) rt_log("folder text: %s/text/%s.json: \"%s\" is too long with its words", t->mod, l->lang, t->use[i].name);
        else if (t->use[i].args && !format_ok(l->text[i], t->use[i].args)) {   // what the code fills in is the finished text
            rt_log("folder text: %s/text/%s.json: \"%s\" has other %% parts with its words in: not used", t->mod, l->lang, t->use[i].name);
            free((char *)l->text[i]);
            l->text[i] = NULL;
        }
    }
    free(ws.w);
out:
    for (int i = 0; raw && i < t->n; i++) free(raw[i]);
    free(raw), free(text), free(s);
}

static Loaded *texts_in(const FolderTexts *t, const char *lang, int ours) {   // lang: known_lang's; NULL: out of memory
    for (Loaded *l = loaded; l; l = l->next)
        if (l->t == t && l->lang == lang && l->ours == ours && (!ours || !l->has_words || l->words == words_state)) return l;
    Loaded *l = calloc(1, sizeof *l);
    if (!l || !(l->text = calloc((size_t)t->n + 1, sizeof *l->text))) return free(l), NULL;
    l->t = t, l->lang = lang, l->ours = ours, l->words = words_state;
    read_texts(l);
    l->next = loaded, loaded = l;
    return l;
}

// ---- the lists in use

typedef struct Set {
    struct Set *next;
    FolderTexts *t;
    int names;      // texts shown by their name
    uint8_t said[]; // ... and logged
} Set;
static Set *sets;

// Publishes the list's texts in the language now wanted.
static void refresh(Set *s) {
    FolderTexts *t = s->t;
    const char *lang = place_lang(t->language), *en_lang = known_lang("en");
    const int ours = !strcmp(lang, lang_of_words());
    Loaded *l = texts_in(t, lang, ours), *en = lang == en_lang ? l : texts_in(t, en_lang, ours);
    if (!l || !en) return;
    if (!l->now || l->en != en) {
        const char **now = calloc((size_t)t->n + 1, sizeof *now);
        if (!now) return;
        for (int i = 0; i < t->n; i++) now[i] = l->text[i] ? l->text[i] : en->text[i];
        l->now = now, l->en = en;
    }
    int names = 0, english = 0;
    const char *first = "";
    for (int i = 0; i < t->n; i++) {
        if (!t->use[i].name) continue;
        if (l->now[i]) {
            if (!l->text[i] && !english++) first = t->use[i].name;
            continue;
        }
        names++;
        if (!s->said[i]) rt_log("folder text: %s: no text \"%s\"; its name is shown", t->mod, t->use[i].name);
        s->said[i] = 1;
    }
    if (english && !l->said) rt_log("folder text: %s: %d text(s) not in %s, English shown (%s%s)", t->mod, english, lang, first, english > 1 ? ", ..." : "");
    l->said = 1;
    s->names = en->there ? names : t->n;
    if (t->now == l->now) return;
    __atomic_store_n(&t->now, l->now, __ATOMIC_RELEASE);
    __atomic_add_fetch(&version_, 1, __ATOMIC_RELEASE);
}

static void refresh_all(void) {
    for (Set *s = sets; s; s = s->next) refresh(s);
}

const char *folder_text(const FolderTexts *t, int i) {
    if (!t || i < 0 || i >= t->n) return "";
    const char *const *now = __atomic_load_n(&t->now, __ATOMIC_ACQUIRE);
    if (now && now[i]) return now[i];
    return t->use[i].name ? t->use[i].name : "";   // "": a number the list leaves out
}

const char *folder_text_in(const FolderTexts *t, const char *lang, int i) {
    if (!t || !(lang = known_lang(lang)) || i < 0 || i >= t->n) return NULL;
    plat_mutex_lock(&lock);
    const Loaded *l = texts_in(t, lang, !strcmp(lang, lang_of_words()));
    const char *s = l ? l->text[i] : NULL;
    plat_mutex_unlock(&lock);
    return s;
}

int folder_texts_load(FolderTexts *t) {
    if (!t) return 0;
    plat_mutex_lock(&lock);
    Set *s = sets;
    while (s && s->t != t) s = s->next;
    if (!s && (s = calloc(1, sizeof *s + (size_t)t->n))) {
        s->t = t, s->names = t->n, s->next = sets;
        __atomic_store_n(&sets, s, __ATOMIC_RELEASE);
        refresh(s);
    }
    const int names = s ? s->names : t->n;
    plat_mutex_unlock(&lock);
    return names;
}

uint32_t folder_texts_version(void) { return __atomic_load_n(&version_, __ATOMIC_ACQUIRE); }

void folder_texts_words(void) {
    if (!__atomic_load_n(&words_wanted, __ATOMIC_ACQUIRE)) return;
    plat_mutex_lock(&lock);
    if (words_read()) refresh_all();
    plat_mutex_unlock(&lock);
}

void folder_texts_poll(void) {
    static unsigned seen;
    static uint64_t next_ms;
    if (!__atomic_load_n(&sets, __ATOMIC_ACQUIRE)) return;
    const unsigned v = cfg_version();
    if (v != seen) {
        seen = v;
        plat_mutex_lock(&lock);
        refresh_all();   // finds the arrays it has when no language changed
        plat_mutex_unlock(&lock);
    }
    if (!__atomic_load_n(&words_wanted, __ATOMIC_ACQUIRE)) return;
    const uint64_t now = plat_now_ms();
    if (now < next_ms) return;
    next_ms = now + 500;
    folder_texts_words();
}
