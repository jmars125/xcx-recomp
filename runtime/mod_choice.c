// Mods that decide (mod_choice.h).
//
// Who may touch what. The modules are loaded and let go on the overlay's thread; a question comes on the game's. The lock is held for a question
// (bounded by its steps) and here only to put another list in the old one's place, never while a library loads or a line is logged, so the game
// never waits for a disk. A module that broke in a question says so at the next update: a line in the log costs the game's call more than it.
// One exception, once a mod: mod_store.c logs a `shared` with a name that can't be one.
#include "mod_choice.h"
#include "host.h"
#include "mod_ids.h"
#include "mod_json.h"
#include "mod_state.h"
#include "mod_status.h"
#include "mod_store.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "wasm_kit.h"
#include "wasm_lib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { START_STEPS = 1000000, FILE_MAX = 1 << 20 };   // as mod_draw.c's
#define WINDOW_NS 16000000ull
#define LOG "mod choice: "

typedef struct {
    char id[64], folder[65], sha[65];   // sha: of its .wasm
    void *lib;
    const WasmModApi *api;
    ModStore *store;                    // what the mod's parts share: a question may read it
    int8_t place[MOD_CHOICE_KINDS];     // of the question among those its module answers, -1 none
    uint8_t number;                     // mod_choice_ask's
    // under the lock
    int live, code, short_stack;        // code: why it stopped
    uint32_t steps, most;               // of the question that stopped it; the most one took
    int tell;                           // it stopped, and nobody was told
} Decider;

static const char *const names[MOD_CHOICE_KINDS] = {[MOD_CHOICE_SQUAD] = "choose_squad", [MOD_CHOICE_PLAYER] = "choose_player"};
static PlatMutex lock = PLAT_MUTEX_INIT;
static Decider deciders[MOD_CHOICE_MAX];
static int ndeciders;
static struct { uint64_t from; uint32_t steps, refused; } window[MOD_CHOICE_KINDS];   // under the lock
static int any[MOD_CHOICE_KINDS];       // somebody decides: read without the lock, so that a game without such mods pays one load
static int news;                        // one stopped in a question, or could not be asked
static void (*listeners[MOD_CHOICE_KINDS])(int);
static char off[ROMFS_MODS_MAX][65];    // folders of the ones whose mod.json asks to decide and that don't
static int noff;

void mod_choice_listen(int kind, void (*changed)(int any)) { listeners[kind] = changed; }

// lock held. gone: the kinds, a bit each, for which one stopped or was taken out.
static int kinds_of(const Decider *d) {
    int all = 0;
    for (int k = 0; k < MOD_CHOICE_KINDS; k++) all |= (d->place[k] >= 0) << k;
    return all;
}
static void count_live(int gone) {
    for (int k = 0; k < MOD_CHOICE_KINDS; k++) {
        int n = 0;
        for (int i = 0; i < ndeciders; i++) n += deciders[i].live && deciders[i].place[k] >= 0;
        const int was = __atomic_exchange_n(&any[k], n > 0, __ATOMIC_ACQ_REL);
        if (listeners[k] && (was != (n > 0) || ((gone >> k & 1) && n))) listeners[k](n > 0);
    }
}

// ---- A question
int mod_choice_ask(int kind, WasmQuestion *q, void (*to)(int who, void *arg), void *arg) {
    q->n = 0;
    if (!__atomic_load_n(&any[kind], __ATOMIC_ACQUIRE)) return 0;
    int who = 0;
    plat_mutex_lock(&lock);
    const uint64_t now = plat_now_ns();
    if (now - window[kind].from >= WINDOW_NS) window[kind].from = now, window[kind].steps = 0;
    for (int i = 0; i < ndeciders && !who; i++) {
        Decider *d = &deciders[i];
        if (!d->live || d->place[kind] < 0) continue;
        if (window[kind].steps + MOD_CHOICE_STEPS > MOD_CHOICE_WINDOW) {
            window[kind].refused++, who = -1;
            break;
        }
        if (to) to(d->number, arg);
        const int code = d->api->decide(d->place[kind], q, MOD_CHOICE_STEPS);
        if (code == WASM_MOD_NO_STACK) {   // not its fault, and nothing of it ran
            if (!d->short_stack++) __atomic_store_n(&news, 1, __ATOMIC_RELEASE);
            who = -1;
            break;
        }
        const uint32_t steps = d->api->steps_used(WASM_MOD_DECIDES);
        // and what putting its memory back takes, at the same rate as a copy of the mod's own (shim.c)
        window[kind].steps += (steps < MOD_CHOICE_STEPS ? steps : MOD_CHOICE_STEPS) + (d->api->memory(WASM_MOD_DECIDES) >> 6);
        if (steps > d->most) d->most = steps;
        if (code) {
            d->live = 0, d->code = code, d->steps = steps, d->tell = 1;
            __atomic_store_n(&news, 1, __ATOMIC_RELEASE);
            count_live(kinds_of(d));
            break;   // the next one in line is asked at the next question, when what this one held is gone
        }
        if (!q->n) continue;
        who = d->number;
        if (q->n < q->cap) memset((char *)q->answer + q->n, 0, q->cap - q->n);   // what one that passed had put there
    }
    plat_mutex_unlock(&lock);
    return who;
}

// ---- Coming and going (the overlay's thread)
static void left_out(const char *folder, const char *why) {
    rt_log(LOG "%s: decides nothing: %s", folder, why);
    if (noff < ROMFS_MODS_MAX) snprintf(off[noff++], sizeof off[0], "%s", folder);
}

// The module a mod.json names, read: its hash in sha. 0: none, or one with a mistake (said).
static int module_of(const char *folder, char sha[65]) {
    char path[1300], name[64];
    uint64_t n = 0;
    if (snprintf(path, sizeof path, "%s/%s/mod.json", romfs_mods_dir(), folder) >= (int)sizeof path) return 0;
    char *text = (char *)plat_file_read(path, &n);
    if (!text) return 0;
    const int has = json_has(text, n, "decide");
    const size_t len = has && json_copy(text, n, "decide", name, sizeof name) ? strlen(name) : 0;
    // without "requires" an older game would run the mod without its decisions
    const int needs = json_lists(text, text + n, "requires", "mod-choices");
    free(text);
    if (!has) return 0;
    if (len <= 5 || strcmp(name + len - 5, ".wasm") || strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789_-") != len - 5)
        return left_out(folder, "\"decide\" is the name of a .wasm file in the mod's folder (a-z, 0-9, _ and -)"), 0;
    if (!needs) return left_out(folder, "it needs \"requires\": [\"mod-choices\"]"), 0;
    snprintf(path, sizeof path, "%s/%s/%s", romfs_mods_dir(), folder, name);
    const int64_t size = plat_file_size(path);
    uint8_t *wasm = size > 0 && size <= FILE_MAX ? plat_file_read(path, &n) : NULL;
    if (!wasm) return left_out(folder, "its .wasm file is not there, can't be read or is larger than 1 MB"), 0;
    wasm_hash(wasm, n, sha);
    free(wasm);
    return 1;
}

// 1: it can be asked. Nobody asks it meanwhile, so the lock is not held for it.
static int start(Decider *d) {
    char text[80];
    const int code = d->api->start(WASM_MOD_DECIDES, START_STEPS);
    if (code) rt_log(LOG "%s: its module %s at its start: it decides nothing until a save loads", d->id, wasm_stop_text(code, text, sizeof text));
    return !code;
}

static void let_go(Decider *d) {
    char text[80];
    if (d->tell) rt_log(LOG "%s: stopped: it %s (%u steps)", d->id, wasm_stop_text(d->code, text, sizeof text), d->steps);
    if (d->api) d->api->end(WASM_MOD_DECIDES);
    wasm_lib_close(d->lib, d->id);
    mod_store_close(d->store);
    rt_log(LOG "%s: off (at most %u steps a question)", d->id, d->most);
}

static int open_module(Decider *d) {
    static uint8_t number;
    const char *why = NULL;
    int kinds = 0;
    d->lib = wasm_lib_open(d->sha, d->id, &d->api, &why);
    if (!d->lib) return d->api = NULL, left_out(d->folder, why), 0;
    for (int k = 0; k < MOD_CHOICE_KINDS; k++) {
        d->place[k] = -1;
        for (int i = 0; d->api->questions && d->api->questions[i]; i++)
            if (!strcmp(d->api->questions[i], names[k])) d->place[k] = (int8_t)i, kinds++;
    }
    if (!kinds) return wasm_lib_close(d->lib, d->id), d->lib = NULL, left_out(d->folder, "its module answers no question the game asks (choose_squad, choose_player)"), 0;
    d->store = mod_store_open(d->id);
    d->api->keep_host(WASM_MOD_DECIDES, mod_store_answer, d->store);
    if (!++number) number = 1;
    d->number = number;
    d->live = start(d);
    if (d->live) rt_log(LOG "%s: on", d->id);
    return 1;
}

static void read_mods(void) {
    static char folders[ROMFS_MODS_MAX][65];
    static Decider next[MOD_CHOICE_MAX], gone[MOD_CHOICE_MAX];
    const int n = romfs_mods_enabled(folders, ROMFS_MODS_MAX);
    int count = 0, ngone = 0;
    noff = 0;
    for (int i = 0; i < n; i++) {
        Decider d = {0};
        if (!module_of(folders[i], d.sha)) continue;
        if (count == MOD_CHOICE_MAX) {
            left_out(folders[i], "as many mods as there can be decide already");
            continue;
        }
        snprintf(d.folder, sizeof d.folder, "%s", folders[i]);
        mod_ids_id_of(folders[i], d.id);
        next[count++] = d;
    }
    // Out with the ones that left, for the game first: whoever stays keeps its library.
    plat_mutex_lock(&lock);
    int stay = 0, left = 0;
    for (int i = 0; i < ndeciders; i++) {
        int k = 0;
        while (k < count && (strcmp(next[k].id, deciders[i].id) || strcmp(next[k].sha, deciders[i].sha))) k++;
        if (k < count) deciders[stay++] = deciders[i];
        else gone[ngone++] = deciders[i], left |= kinds_of(&deciders[i]);
    }
    ndeciders = stay;
    if (ngone) count_live(left);
    plat_mutex_unlock(&lock);
    for (int i = 0; i < ngone; i++) let_go(&gone[i]);
    // Then the new ones are loaded, and all are put in load order.
    int made = 0;
    for (int i = 0; i < count; i++) {
        int k = 0;
        while (k < stay && strcmp(deciders[k].id, next[i].id)) k++;
        Decider d = next[i];   // of one that stays only the names: its own entry is taken below, as a question may change it meanwhile
        int twin = 0;
        for (int j = 0; j < made; j++) twin |= !strcmp(next[j].sha, d.sha);
        for (int j = 0; j < stay && k == stay; j++) twin |= !strcmp(deciders[j].sha, d.sha);
        // the system loads one file once: the two would share one memory
        if (twin) left_out(d.folder, "its module is the same file as another mod's");
        else if (k < stay || open_module(&d)) next[made++] = d;
    }
    plat_mutex_lock(&lock);
    for (int i = 0; i < made; i++)
        for (int k = 0; !next[i].lib && k < stay; k++)
            if (!strcmp(deciders[k].id, next[i].id)) next[i] = deciders[k];
    memcpy(deciders, next, (size_t)made * sizeof *next), ndeciders = made;
    count_live(0);
    plat_mutex_unlock(&lock);
}

static void say_news(void) {
    static int said_stack;
    char text[80];
    for (int i = 0; i < ndeciders; i++) {
        Decider *d = &deciders[i];
        plat_mutex_lock(&lock);
        const int tell = d->tell, code = d->code, live = d->live, short_stack = d->short_stack;
        const uint32_t steps = d->steps;
        d->tell = 0;
        plat_mutex_unlock(&lock);
        if (short_stack && !said_stack++) rt_log(LOG "%s: could not be asked: the game's thread had too little stack left there", d->id);
        if (!tell) continue;
        rt_log(LOG "%s: stopped: it %s (%u steps): it decides nothing until a save loads", d->id, wasm_stop_text(code, text, sizeof text), steps);
        if (!live) mod_status_set(d->folder, UI_MODS_STATUS_NOT_DECIDING, NULL, 0);
    }
}

// Only this thread changes the list. What a question writes meanwhile (live, most, refused) is read here without the lock: whole numbers for
// the log and the Mods tab, and one that stops just now is news at the next frame.
void mod_choice_update(void) {
    static uint32_t gen = ~0u, switches, loads, said_refused[MOD_CHOICE_KINDS];
    const uint32_t g = romfs_mods_generation(), s = mod_state_switches(), l = mod_state_save_loads();   // before the reads they stand for
    // a switch counts twice: the list is new, and a little later the mods' state is read again, which takes the lines in the Mods tab away
    const int listed = g != gen, said = listed || s != switches, loaded = l != loads;
    if (listed) gen = g, read_mods();
    switches = s, loads = l;
    if (!ndeciders && !noff) return;
    if (loaded) {
        int back[MOD_CHOICE_MAX];
        for (int i = 0; i < ndeciders; i++) back[i] = !deciders[i].live && start(&deciders[i]);
        plat_mutex_lock(&lock);
        for (int i = 0; i < ndeciders; i++) deciders[i].live |= back[i];
        count_live(0);
        plat_mutex_unlock(&lock);
    }
    if (__atomic_load_n(&news, __ATOMIC_ACQUIRE) && __atomic_exchange_n(&news, 0, __ATOMIC_ACQ_REL)) say_news();
    if (!said && !loaded) return;
    // a line on a mod's row is one save's, and a switch takes it away too
    for (int i = 0; i < noff; i++) mod_status_set(off[i], UI_MODS_STATUS_NOT_DECIDING, NULL, 0);
    for (int i = 0; i < ndeciders; i++)
        if (!deciders[i].live) mod_status_set(deciders[i].folder, UI_MODS_STATUS_NOT_DECIDING, NULL, 0);
    for (int k = 0; k < MOD_CHOICE_KINDS; k++)
        if (window[k].refused != said_refused[k])
            said_refused[k] = window[k].refused, rt_log(LOG "%s: %u questions were left out: more than %d steps in one frame", names[k], window[k].refused, MOD_CHOICE_WINDOW);
}
