// runtime/mod_screen.c with its neighbors played here: the mods' list, the pad, the clock and the libraries. The mod.json files are real,
// under the folder given: tests/mod_screen_test.py makes them. Both threads are this one, as the lock is all they share.
#include "../runtime/mod_screen.c"
#include <stdarg.h>
static int fails;
#define WANT(ok, ...) do { if (!(ok)) { fails++; printf("line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static char said[1 << 16], root[1000], toast[200];
void rt_log(const char *fmt, ...) {
    va_list a;
    va_start(a, fmt);
    const size_t n = strlen(said);
    vsnprintf(said + n, sizeof said - n - 1, fmt, a);
    strcat(said, "\n");
    va_end(a);
}
static int heard(const char *s) { const int y = strstr(said, s) != NULL; if (!y) printf("said: %s", said); said[0] = 0; return y; }

static const char *on[8];
static uint32_t gen = 1, switches_, save_loads, rules_v = 1, pages_v = 1;
static int no_row, stopped_lines, reads;
void mod_status_set(const char *id, UiTextId text, const int32_t *args, int n) { (void)id, (void)args, (void)n; no_row += text == UI_MODS_STATUS_NO_ROW, stopped_lines += text == UI_MODS_STATUS_PAGE_STOPPED; }
const char *ui_text(UiTextId id) { (void)id; return "%s stopped"; }
int mod_action_toast(const char *owner, const char *text) { (void)owner; snprintf(toast, sizeof toast, "%s", text); return 1; }
const char *romfs_mods_dir(void) { return root; }
int romfs_mods_enabled(char (*ids)[65], int cap) { int n = 0; for (int i = 0; i < 8 && n < cap; i++) if (on[i]) snprintf(ids[n++], 65, "%s", on[i]); return n; }
static int busy, waited;   // busy: that many looks find another thread at the list, and the old one is what there is
int romfs_mods_settled(void) { return !busy || !--busy; }
int romfs_mods_numbered(char (*ids)[65], int cap) { return busy ? 0 : romfs_mods_enabled(ids, cap); }
uint32_t romfs_mods_generation(void) { return gen; }
uint32_t mod_state_switches(void) { return switches_; }
uint32_t mod_state_save_loads(void) { return save_loads; }
static int f1;
int menu_is_open(void) { return f1; }
int mod_ids_id_of(const char *folder, char out[64]) { snprintf(out, 64, "%s", folder); return 1; }
uint32_t mod_rules_version(void) { return rules_v; }
int mod_rules_values(const char *owner, ModRulesValues *out) { (void)owner; memset(out, 0, sizeof *out), strcpy(out->name[0], "chain"), out->v[0] = 7; return 1; }
uint32_t mod_data_pages_version(void) { return pages_v; }
int mod_data_page(const char *folder, ModView *out) { (void)folder; out->field_count = 1, strcpy(out->fields[0].id, "big"), out->fields[0].value = 3, out->fields[0].next_start = 0; return 1; }
const char *game_fact_name(const char *name) { return !strcmp(name, "art.9") ? "Nine" : !strcmp(name, "art.9.range") ? "" : NULL; }   // tests/game_facts_check.c
int mod_texts_load(const char *folder) { (void)folder; return 1; }
const char *mod_texts_get(const char *folder, const char *name) { return strcmp(folder, "a") ? NULL : !strcmp(name, "row") ? "A row" : !strncmp(name, "art.", 4) ? "the folder's" : NULL; }
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    FILE *f = fopen(path, "rb");
    reads++;
    if (!f) return NULL;
    uint8_t *b = calloc(1, 1 << 16);
    *size = fread(b, 1, 1 << 16, f);
    fclose(f);
    return b;
}
int64_t plat_file_size(const char *path) { uint64_t n; uint8_t *b = plat_file_read(path, &n); free(b); return b ? (int64_t)n : -1; }
void wasm_hash(const void *p, size_t n, char out[65]) { snprintf(out, 65, "%.*s", (int)n, (const char *)p); }
static int held_lock;
void plat_mutex_lock(PlatMutex *m) { (void)m; WANT(!held_lock, "the lock twice"); held_lock = 1; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; held_lock = 0; }
static uint64_t clock_ns = 5000000000ull;
uint64_t plat_now_ns(void) { return clock_ns; }
void plat_sleep_ms(uint32_t ms) { clock_ns += ms * 1000000ull, waited += (int)ms; }
static uint64_t pad;
static int32_t stick[2];
static int blocked;
void input_block(int b) { blocked = b; }
static int told;                // how often a script heard that its page closed
static char told_id[65];
void mod_game_page_closed(const char *owner) { WANT(!held_lock && !blocked && !mod_screen_up(), "told too early"); told++, snprintf(told_id, sizeof told_id, "%s", owner); }
void input_poll_ui(uint64_t *b, int32_t *lx, int32_t *ly, int32_t *rx, int32_t *ry) { *b = pad, *lx = stick[0], *ly = stick[1], *rx = *ry = 0; }

// What it keeps (mod_store.c): one store, for the page that is up
struct ModStore { char id[65]; };
static ModStore a_store;
static int store_users, keeps;
ModStore *mod_store_open(const char *id) { snprintf(a_store.id, sizeof a_store.id, "%s", id); return store_users++, &a_store; }
void mod_store_close(ModStore *s) {
    if (!s) return;
    WANT(s == &a_store && store_users > 0, "a store closed twice");
    store_users--;
}
void mod_store_answer(void *s, const WasmKeepAsk *k, uint32_t *out) { (void)s, (void)k, (void)out; }
static void f_keep(int side, WasmKeepAnswer answer, void *s) {
    WANT(side == WASM_MOD_SCREEN && answer == mod_store_answer && s == &a_store && !strcmp(a_store.id, mod.row.id) && store_users >= 1, "whose store");
    keeps++;
}

// The module: what it was called with, what it answers.
static struct { int open, starts, ends, opens, inputs, draws, start_code, code, code_at, close_at; uint32_t open_ms; const char *missed; uint32_t down[64], held[64], ms, steps, budget[64]; int calls; } fake;
static int f_start(int side, uint32_t steps) { (void)steps; WANT(side == WASM_MOD_SCREEN && !held_lock && keeps && store_users >= 1, "its start"); fake.starts++; return fake.start_code; }
static uint32_t f_steps(int side) { (void)side; return fake.steps; }
static void f_end(int side) { fake.ends += side == WASM_MOD_SCREEN; }
static int f_screen(int what, uint32_t a, uint32_t b, const WasmModFeed *feed, uint32_t steps, WasmPage *page) {
    static WasmPageShape one = {.what = WASM_PAGE_RECT};
    WANT(!held_lock && feed->nvalues == 1 && feed->values[0] == 7 && feed->nsettings == 1 && feed->settings[0] == 3, "what it may read");
    fake.budget[fake.calls++ & 63] = steps;
    if (what == WASM_SCREEN_OPEN) fake.opens++, fake.open_ms = a;
    if (what == WASM_SCREEN_INPUT) fake.down[fake.inputs & 63] = a, fake.held[fake.inputs++ & 63] = b;
    if (what == WASM_SCREEN_DRAW) fake.draws++, fake.ms = a;
    *page = (WasmPage){&one, "", what == WASM_SCREEN_DRAW, fake.close_at == what + 1};
    return fake.code_at == what + 1 ? fake.code : 0;
}
static void f_host(WasmPageMeasure m, void *user) { WANT(m && !user, "the measure"); }
static const char *f_missed(int side) { return side == WASM_MOD_SCREEN ? fake.missed : NULL; }
static const WasmModApi api = {.abi = WASM_MOD_ABI, .start = f_start, .steps_used = f_steps, .missed = f_missed, .end = f_end, .screen = f_screen, .screen_host = f_host, .keep_host = f_keep}, no_page = {.abi = WASM_MOD_ABI, .start = f_start, .end = f_end};
void *wasm_lib_open(const char *sha, const char *id, const WasmModApi **out, const char **why) {
    *why = "it was not made";
    WANT(!strcmp(id, mod.row.id), "opened for %s", id);
    if (*sha == 'x') return *out = &api, NULL;
    *out = *sha == 'n' ? &no_page : &api;
    return fake.open++, &fake;
}
void wasm_lib_close(void *lib, const char *id) {
    if (!lib) return;
    WANT(lib == &fake && !strcmp(id, mod.row.id), "another library, or closed for %s", id);
    fake.open--;
}
const char *wasm_stop_text(int code, char *buf, size_t cap) { snprintf(buf, cap, "stopped with %d", code); return buf; }
static float measure(void *u, int w, const char *t, uint32_t l, float s, float x, float y) { (void)u, (void)w, (void)t, (void)l, (void)s, (void)x, (void)y; return 0; }

static ModScreenFrame f;
static int frame(void) { return mod_screen_frame(measure, &f); }
static int tick(uint64_t buttons, int ms) { pad = buttons, clock_ns += (uint64_t)ms * 1000000ull; return mod_screen_tick(); }
static void open_a(void) {
    memset(&fake, 0, sizeof fake), said[0] = toast[0] = 0, told = 0;
    pad = 1;
    WANT(mod_screen_answer(MOD_LIST_INTEL, 0, 6) && mod_screen_up() && blocked, "not open");
    WANT(tick(1, 16) && !npress, "the A that chose the row");
    WANT(tick(0, 16) && frame() && fake.open == 1 && fake.starts == 1 && fake.opens == 1 && fake.draws == 1 && !fake.inputs, "its first frame");
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    snprintf(root, sizeof root, "%s", argc > 1 ? argv[1] : ".");
    mod_screen_rows_update();
    WANT(!mod_screen_rows(MOD_LIST_INTEL) && !mod_screen_live() && !frame(), "a row out of nothing");
    // rows, and why the others have none
    static const struct { const char *mod, *why; } bad[] = {{"bad-list", "its \"list\" has to be"}, {"no-list", "needs \"party-list\""}, {"bad-label", "it has no \"label\""}, {"bad-file", "its \"screen\" has to be the name"}, {"no-needs", "the mod needs \"mod-screens\""}, {"bad-kind", "it has to be an object"}};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        on[0] = bad[i].mod, gen++, no_row = 0;
        mod_screen_rows_update(), mod_screen_watch();
        WANT(heard(bad[i].why) && no_row == 1 && !nrows, "%s", bad[i].mod);
    }
    on[0] = "none", gen++, mod_screen_rows_update(), mod_screen_watch();
    WANT(!nrows && no_row == 1, "a mod without a page");
    on[0] = "a", on[1] = "none", on[2] = "b", on[3] = "c", gen++, no_row = 0;
    mod_screen_rows_update(), mod_screen_watch();
    WANT(mod_screen_rows(MOD_LIST_INTEL) == 2 && no_row == 1 && heard("that list has no room"), "%d rows", nrows);
    WANT(!strcmp(mod_screen_label(MOD_LIST_INTEL, 0), "A row") && !strcmp(mod_screen_label(MOD_LIST_INTEL, 1), "{gone}") && !*mod_screen_label(MOD_LIST_INTEL, 2), "labels");
    // Party's list has room for one, whatever Intel's holds; at boot a row counts though its .wasm isn't there yet
    WANT(mod_screen_wanted(MOD_LIST_INTEL) && !mod_screen_wanted(MOD_LIST_PARTY), "wanted");
    on[1] = "p", on[2] = "q", on[3] = "b", gen++, no_row = 0;
    WANT(mod_screen_wanted(MOD_LIST_PARTY), "not wanted");
    // another thread is at the list: waited for, and not for ever
    busy = 40, waited = 0;
    WANT(mod_screen_wanted(MOD_LIST_PARTY) && waited >= 38 && waited < 45 && !heard("was busy"), "busy for a while: waited %d", waited);
    busy = 1 << 30, waited = 0;
    WANT(!mod_screen_wanted(MOD_LIST_PARTY) && waited == 2000 && heard("was busy"), "busy for good: waited %d", waited);
    busy = 0;
    mod_screen_rows_update(), mod_screen_watch();
    WANT(mod_screen_rows(MOD_LIST_INTEL) == 2 && mod_screen_rows(MOD_LIST_PARTY) == 1 && no_row == 1 && !strcmp(mod_screen_label(MOD_LIST_PARTY, 0), "Ours"), "Party's row");
    WANT(mod_screen_answer(MOD_LIST_PARTY, 0, 0) && !mod_screen_answer(MOD_LIST_PARTY, 1, 0), "Party's answers");
    on[1] = "none", on[2] = "b", on[3] = "c", gen++, no_row = 0;
    mod_screen_rows_update(), mod_screen_watch();
    WANT(heard("that list has no room"), "c again");
    const int had = reads;
    mod_screen_rows_update(), mod_screen_watch();
    WANT(reads == had && no_row == 1, "read again");
    save_loads++, mod_screen_watch(), mod_screen_watch();
    WANT(no_row == 2, "the line of the save before: %d", no_row);
    switches_++, mod_screen_watch();
    WANT(no_row == 3 && !heard("no row"), "after a switch: %d", no_row);
    WANT(mod_screen_answer(MOD_LIST_INTEL, 1, 0) && !mod_screen_answer(MOD_LIST_INTEL, 2, 0) && mod_screen_answer(MOD_LIST_INTEL, 0, 1) && !mod_screen_answer(MOD_LIST_INTEL, 0, 3), "the menu's questions");
    WANT(mod_screen_answer(MOD_LIST_INTEL, 0, 4), "nothing is up");
    // presses: each once, in order, also while no frame takes them
    open_a();
    WANT(fake.open_ms == clock_ns / 1000000, "the clock as it opens");
    WANT(f.alpha > 0.1f && f.alpha < 0.5f && f.page->n == 1, "fading in: %g", f.alpha);
    tick(1, 16), tick(1, 16), tick(0, 16), tick(1 << 13, 16), tick(1 << 13 | 4, 16), tick(0, 16);
    WANT(frame() && fake.inputs == 3 && fake.down[0] == 1 && fake.down[1] == 1 << 13 && fake.down[2] == 4 && fake.held[2] == (1 << 13 | 4), "%d presses", fake.inputs);
    WANT(tick(0, 200) && frame() && fake.inputs == 3 && f.alpha == 1 && fake.ms == clock_ns / 1000000, "up");
    stick[0] = 20000, tick(0, 16), stick[0] = 0, tick(0, 16), stick[1] = -20000, tick(1ull << 19 | 1 << 8, 16), stick[1] = 0, tick(0, 16);
    WANT(frame() && fake.inputs == 5 && fake.down[3] == 1 << 14 && fake.down[4] == 1 << 15, "the stick, and buttons a page does not hear");
    // a held direction: once, after 0.35 s again, then every 0.08 s; what no frame took does not pile up
    fake.inputs = 0;
    for (int i = 0; i < 60; i++) tick(1 << 15, 10), frame();   // 0.6 s
    WANT(fake.inputs >= 4 && fake.inputs <= 5, "%d times in 0.6 s", fake.inputs);
    fake.inputs = 0;
    for (int i = 0; i < 100; i++) tick(1 << 15, 10);
    WANT(frame() && fake.inputs == 1, "%d after a second without a frame", fake.inputs);
    fake.inputs = 0, tick(0, 16), tick(1 << 15, 16), tick(1 << 15, 400), tick(1 << 15, 16);
    WANT(frame() && fake.inputs == 1, "a hitch is no repeat: %d", fake.inputs);
    tick(0, 16), fake.inputs = 0;
    for (int i = 0; i < 40; i++) tick(4, 1), tick(0, 1);
    WANT(frame() && fake.inputs == PRESSES, "%d of 40", fake.inputs);
    // one limit of steps for the frame
    fake.calls = 0, fake.steps = 60000, tick(1, 16), tick(5, 16), tick(0, 16), frame();
    WANT(fake.calls == 3 && fake.budget[0] == STEPS && fake.budget[1] == STEPS - 60000 && fake.budget[2] == 1, "%u %u %u", fake.budget[0], fake.budget[1], fake.budget[2]);
    fake.steps = 0;
    // it closes itself: the pad is the game's again, the menu goes on, its library is let go
    fake.close_at = WASM_SCREEN_INPUT + 1, tick(2, 16);
    WANT(!frame() && !mod_screen_up() && !blocked && !fake.open && !store_users && fake.ends == 1 && !mod_screen_live() && !tick(0, 16) && mod_screen_answer(MOD_LIST_INTEL, 0, 4) && !stopped_lines, "closed");
    WANT(told == 1 && !strcmp(told_id, "a"), "its script heard it %d times, for %s", told, told_id);
    mod_screen_close(), frame();
    WANT(told == 1, "closed when nothing was up");
    // each kind of fault, said, and the page opens anew after it
    for (int k = 0; k < 3; k++) {
        open_a();
        fake.code = 3, fake.code_at = k + 1, stopped_lines = 0;
        if (!k) { mod_screen_close(), frame(), fake.code_at = 0, pad = 1; mod_screen_open(MOD_LIST_INTEL, 0), fake.code_at = 1, fake.starts = 0; }
        else tick(1, 16);
        WANT(!frame() && !mod_screen_up() && !blocked && !fake.open && stopped_lines == 1 && !strcmp(toast, "a stopped") && heard("stopped with 3"), "fault %d", k);
        WANT(told == (k ? 1 : 2), "fault %d: heard %d times", k, told);
    }
    // one that fails at its start: its store is closed too
    fake.start_code = 3, stopped_lines = 0, told = 0, pad = 1, mod_screen_open(MOD_LIST_INTEL, 0);
    WANT(!frame() && !mod_screen_up() && told == 1 && stopped_lines == 1 && !fake.open && !store_users && heard("its start stopped with 3"), "a start that fails");
    WANT(!frame() && !frame() && !store_users, "nothing up");
    fake.start_code = 0;
    // a library that can't be had, a module without a page, no file
    mod_screen_open(MOD_LIST_INTEL, 1);   // b: "x"
    WANT(!frame() && !mod_screen_up() && heard("it was not made") && told == 2 && !strcmp(told_id, "b") && !fake.open, "no library");
    on[2] = NULL, on[1] = "no-page", gen++, mod_screen_rows_update();
    WANT(!strcmp(mod_screen_label(MOD_LIST_INTEL, 1), "Plain"), "a label as it stands");
    mod_screen_open(MOD_LIST_INTEL, 1);
    WANT(!frame() && !mod_screen_up() && heard("its module has no page") && told == 3 && !fake.open && !store_users, "no page");
    on[1] = NULL;
    on[0] = "no-file", on[2] = on[3] = NULL, gen++, mod_screen_rows_update();
    mod_screen_open(MOD_LIST_INTEL, 0);
    WANT(!frame() && !mod_screen_up() && heard("its .wasm file is not there") && told == 4, "no file");
    on[0] = "a", gen++, mod_screen_rows_update();
    // the menu goes away under it; a hitch is not that
    open_a();
    clock_ns += 3000000000ull;
    WANT(frame() && mod_screen_up(), "a hitch");
    for (int i = 0; i < STALE_FRAMES; i++) frame();
    WANT(!mod_screen_up() && !blocked && !fake.open && heard("the menu stopped asking") && told == 1, "the menu went away");
    // B held leaves a page that does not answer to it
    open_a();
    for (int i = 0; i < 140; i++) tick(2, 10), frame();
    WANT(mod_screen_up(), "left too early");
    for (int i = 0; i < 20; i++) tick(2, 10);
    WANT(!mod_screen_up() && !blocked && heard("B was held") && told == 1, "not left");
    WANT(mod_screen_live() && !frame() && !fake.open && !mod_screen_live(), "its library");
    // closed and opened again between two frames: a new start, not the old memory
    open_a();
    mod_screen_close(), mod_screen_open(MOD_LIST_INTEL, 0);
    WANT(frame() && fake.starts == 2 && fake.ends == 1 && fake.open == 1 && fake.opens == 2 && store_users == 1 && told == 1, "opened again");
    // F1 over the page: what closes it is not the page's, nor is a B held since
    tick(0, 16), frame(), fake.inputs = 0;
    f1 = 1, tick(0, 16), tick(2, 16), f1 = 0, tick(2, 16), tick(2, 16), frame();
    WANT(!fake.inputs && mod_screen_up(), "the B that closed F1");
    tick(0, 16), tick(2, 16), frame();
    WANT(fake.inputs == 1, "the next B: %d", fake.inputs);
    // a name the mod does not have: said once
    fake.missed = "chian", said[0] = 0, frame(), frame();
    WANT(strstr(said, "chian") && !strstr(strstr(said, "chian") + 1, "chian"), "a name it does not have");
    // its mod is turned off, another one stays
    on[1] = "c", gen++, tick(0, 16);
    WANT(frame() && mod_screen_up(), "another mod came");
    on[0] = NULL, gen++;
    WANT(!frame() && !mod_screen_up() && !blocked && !fake.open && heard("the mod was turned off") && told == 1, "its mod is off: heard %d times", told);
    on[0] = "a", on[1] = NULL, gen++, mod_screen_rows_update(), on[0] = NULL, gen++;   // the menu still shows its row
    mod_screen_open(MOD_LIST_INTEL, 0);
    WANT(!frame() && !mod_screen_up() && !fake.open && told == 1, "a row of a mod that is off");
    on[0] = "a", gen++, mod_screen_rows_update();
    // a stick that never rests does not take the way out
    memset(&fake, 0, sizeof fake), pad = 1, stick[0] = 20000, mod_screen_open(MOD_LIST_INTEL, 0), said[0] = 0;
    for (int i = 0; i < 170; i++) tick(2, 10), frame();
    WANT(!mod_screen_up() && !fake.inputs && heard("B was held"), "a stuck stick");
    stick[0] = 0;
    // a page in Party's list opens, closes itself and tells its mod's script like one in Intel's
    on[0] = "q", gen++, mod_screen_rows_update(), memset(&fake, 0, sizeof fake), told = 0, pad = 1;
    WANT(mod_screen_answer(MOD_LIST_PARTY, 0, 6) && mod_screen_up() && blocked && !told, "Party's page is not open");
    tick(1, 16), tick(0, 16);
    WANT(frame() && fake.open == 1 && fake.starts == 1 && fake.draws == 1, "its first frame");
    fake.close_at = WASM_SCREEN_INPUT + 1, tick(2, 16);
    WANT(!frame() && !mod_screen_up() && !blocked && !fake.open && told == 1 && !strcmp(told_id, "q"), "Party's page closed: heard %d times, for %s", told, told_id);
    on[0] = "a", gen++, mod_screen_rows_update(), open_a();
    // names and what was left out
    WANT(!strcmp(mod_screen_text("row", NULL), "A row") && !mod_screen_text("no", NULL), "names");
    WANT(!strcmp(mod_screen_text("art.9", NULL), "Nine") && !strcmp(mod_screen_text("art.9.range", NULL), ""), "the game's names come first, an empty one too");
    WANT(!strcmp(mod_screen_text("art.8", NULL), "the folder's"), "a name the game has not is the folder's");
    static const char *const why = "a reason";
    said[0] = 0, mod_screen_left_out(why), mod_screen_left_out(why);
    WANT(strstr(said, why) && !strstr(strstr(said, why) + 1, why), "said twice");
    // no overlay: the page goes, and neither rows nor pages come again
    mod_screen_no_overlay();
    WANT(!mod_screen_up() && !blocked && !fake.open && !mod_screen_rows(MOD_LIST_INTEL) && told == 1, "no overlay");
    mod_screen_open(MOD_LIST_INTEL, 0);
    WANT(!mod_screen_up() && !blocked, "opened without an overlay");
    printf("%s %d\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
