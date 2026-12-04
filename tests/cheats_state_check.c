// runtime/cheats.c on its own, for tests/cheats_state_test.py: reads cheats-enabled.txt from the mods folder given as
// argv[1] (state_read) and prints one "line <text>" per switched-on cheat, with the tab shown as "|". Everything the
// file needs from the rest of the port is stubbed here; the cheat thread and the patch sets are never started.
//
// With "clash" after the folder: code cheats as the setup built them, in two sources. Source "test" has A to H: A, B
// and C all clash with each other (as Damage Dealt x4, x16 and One-Hit Kill do), E clashes with A only, D with
// nothing, and F-G and G-H clash while F-H do not (a chain whose middle cheat loses). Source "mod" has two cheats named
// X that clash with each other, and Y, which clashes with test's H (tools/cheats.py clashes). The cheats-enabled.txt
// in the folder says which are on at load; then the steps given after "clash" run in order: "+<name>" switches a
// cheat on, "-<name>" off, "?<name>" prints its clashes ("?A,B" those of several rows, as a group row asks;
// "%<name>": into a 5-byte buffer, with how many fit), where a name is "A" for test's cheats and "mod:X", "mod:X#2"
// for mod's. Prints "on <test's names>" after the load and after each step, then "all <every cheat on>" and
// "sets <every cheat whose patch set is switched on>", as rt_patch_switch was last called for it.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include CHEATS_SOURCE   // runtime/cheats.c, see the test: it is built from a copy without its #embed

static const char *mods_dir;
static const RtLoaded main_module = {.name = "main"};

// With --code-store leak|clear as the only arguments: two cheats run twice through the interpreter with code_store as
// the code hook. A sets r0 (and with "clear" sets it back to 0); B is a mixed cheat whose one word is at main+0x310 and
// writes it with offset register 0. Prints "log <text>" per log line and "shadow <value>" for B's word.
static int no_read(void *ctx, uint64_t a, void *out, int n) { (void)ctx, (void)a, (void)out, (void)n; return 0; }
static int no_write(void *ctx, uint64_t a, const void *in, int n) { (void)ctx, (void)a, (void)in, (void)n; return 0; }

static int code_store_case(int clear) {
    const char *text = clear ? "[A]\n40000000 00000000 00000008\n40000000 00000000 00000000\n"
                               "[B]\n04000000 00000310 0000000C\n"
                             : "[A]\n40000000 00000000 00000008\n[B]\n04000000 00000310 0000000C\n";
    Source s = {.name = "mod"};
    if (!cheat_parse(text, strlen(text), &s.cheats) || s.cheats.count != 2) return 2;
    for (int k = 0; k < s.cheats.count; k++) s.cheats.cheats[k].enabled = 1;
    static uint64_t addr[1] = {0x310};
    static uint32_t shadow[1];
    CodeCheat code[2] = {{.set = -1, .on = -1}, {.set = -1, .on = -1, .nwords = 1, .addr = addr, .shadow = shadow}};
    s.code = code;
    CheatEnv env = {.read = no_read, .write = no_write, .code = code_store, .ctx = &s};
    for (int pass = 0; pass < 2; pass++) cheat_run(&s.cheats, &env);   // two passes: the line comes once
    printf("shadow %x\n", shadow[0]);
    cheat_free(&s.cheats);
    return 0;
}

const char *romfs_mods_dir(void) { return mods_dir; }
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("log ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}
int cfg_bool(const char *name) { (void)name; return 0; }
const RtGuestLayout *mem_layout(void) { return NULL; }
int mem_frozen(uint64_t a) { (void)a; return 0; }
const RtLoaded *ldr_module(int i) { return i == 0 ? &main_module : NULL; }
const RtConfig *rt_config(void) { return NULL; }
void rt_mods_shutdown(void) {}
static int patch_sets;
int rt_patch_set(const char *name) { (void)name; return patch_sets++; }
static int set_on[64];   // what rt_patch_switch last did with each patch set
void rt_patch_switch(int set, int on) {
    if (set >= 0 && set < 64) set_on[set] = on;
}
void rt_fatal(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    exit(2);
}

static const char clash_text[] = "[A]\n04000000 00001000 11111111\n[B]\n04000000 00001000 22222222\n"
                                 "[C]\n04000000 00001000 33333333\n[D]\n04000000 00002000 44444444\n"
                                 "[E]\n04000000 00001000 55555555\n[F]\n04000000 00003000 66666666\n"
                                 "[G]\n04000000 00003000 77777777\n[H]\n04000000 00003000 88888888\n";
static const char mod_text[] = "[X]\n04000000 00004000 99999999\n[X]\n04000000 00004000 AAAAAAAA\n"
                               "[Y]\n04000000 00003000 BBBBBBBB\n";

static void status_add(const char *key, const char *content, const char *kind, const char *note) {
    status = realloc(status, (size_t)(nstatus + 1) * sizeof *status);
    StatusLine *l = &status[nstatus++];
    snprintf(l->key, sizeof l->key, "%s", key);
    snprintf(l->content, sizeof l->content, "%s", content);
    snprintf(l->kind, sizeof l->kind, "%s", kind);
    l->buttons = 0;
    l->note = strdup(note);
}

// The status line the setup writes for a code cheat: the hash of "<source>/<id>" (the id: its name, "#2" after a
// repeated one) and the hash of its words.
static void status_code(const char *source, const char *id, const char *words, char key[9]) {
    char text[64], content[9];
    int n = snprintf(text, sizeof text, "%s/%s", source, id);
    snprintf(key, 9, "%08X", fnv(text, (size_t)n));
    snprintf(content, sizeof content, "%08X", fnv(words, strlen(words)));
    status_add(key, content, "code", "");
}

// Cheat k of source i as the steps name it: "A", "mod:X", "mod:X#2".
static void label(int i, int k, char *out, size_t cap) {
    const Cheat *c = &sources[i].cheats.cheats[k];
    int seen = 1;
    for (int j = 0; j < k; j++) seen += !strcmp(sources[i].cheats.cheats[j].name, c->name);
    int n = snprintf(out, cap, "%s%s%s", i ? sources[i].name : "", i ? ":" : "", c->name);
    if (seen > 1) snprintf(out + n, cap - (size_t)n, "#%d", seen);
}

static void print_on(void) {
    char name[64];
    printf("on");
    for (int k = 0; k < sources[0].cheats.count; k++)
        if (sources[0].cheats.cheats[k].enabled) printf(" %s", sources[0].cheats.cheats[k].name);
    printf("\nall");
    for (int i = 0; i < nsources; i++)
        for (int k = 0; k < sources[i].cheats.count; k++)
            if (sources[i].cheats.cheats[k].enabled) label(i, k, name, sizeof name), printf(" %s", name);
    printf("\nsets");
    for (int i = 0; i < nsources; i++)
        for (int k = 0; k < sources[i].cheats.count; k++)
            if (sources[i].code[k].set >= 0 && set_on[sources[i].code[k].set])
                label(i, k, name, sizeof name), printf(" %s", name);
    printf("\n");
}

static int clash_main(int argc, char **argv) {
    static const char *const test_words[8] = {
        "04000000 00001000 11111111", "04000000 00001000 22222222", "04000000 00001000 33333333",
        "04000000 00002000 44444444", "04000000 00001000 55555555", "04000000 00003000 66666666",
        "04000000 00003000 77777777", "04000000 00003000 88888888"};
    char key[11][9], note[32];   // A to H, then mod's X, X#2 and Y
    for (int k = 0; k < 8; k++) status_code("test", (const char[]){(char)('A' + k), 0}, test_words[k], key[k]);
    status_code("mod", "X", "04000000 00004000 99999999", key[8]);
    status_code("mod", "X#2", "04000000 00004000 AAAAAAAA", key[9]);
    status_code("mod", "Y", "04000000 00003000 BBBBBBBB", key[10]);
    // In patch file order: A-B, A-C, B-C, A-E, F-G, G-H, then H-Y and mod's X-X#2
    static const int pairs[8][2] = {{0, 1}, {0, 2}, {1, 2}, {0, 4}, {5, 6}, {6, 7}, {7, 10}, {8, 9}};
    for (int p = 0; p < 8; p++) {
        snprintf(note, sizeof note, "%s %s", key[pairs[p][0]], key[pairs[p][1]]);
        status_add("0000CC00", "0000CC00", "clash", note);
    }
    allowed = 1;   // XCX_CHEATS, which cfg_bool here leaves off
    state_read();
    add_source("test", clash_text, sizeof clash_text - 1);
    add_source("mod", mod_text, sizeof mod_text - 1);
    loaded();
    print_on();
    for (int a = 3; a < argc; a++) {
        int rows[4], nrows = 0;   // "?A,B": the clashes of several rows at once, as a group row asks
        char want[64], name[64];
        snprintf(want, sizeof want, "%s", argv[a] + 1);
        for (char *w = strtok(want, ","); w && nrows < 4; w = strtok(NULL, ",")) {
            int at = 0, row = -1;
            for (int i = 0; i < nsources; i++)
                for (int k = 0; k < sources[i].cheats.count; k++, at++)
                    if (label(i, k, name, sizeof name), !strcmp(name, w)) row = at;
            if (row < 0) return 3;
            rows[nrows++] = row;
        }
        int row = rows[0];
        if (argv[a][0] == '?' || argv[a][0] == '%') {   // '%': into 5 bytes, so the list is cut
            char names[256];
            int shown = 0, n = cheats_clash_names(rows, nrows, names, argv[a][0] == '%' ? 5 : sizeof names, &shown);
            if (argv[a][0] == '%') printf("cut %d %d %s\n", n, shown, names);
            else printf("clashes %d %s\n", n, names);
            continue;
        }
        cheats_set(row, argv[a][0] == '+');
        print_on();
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "--code-store")) return code_store_case(!strcmp(argv[2], "clear"));
    if (argc < 2) return 2;
    mods_dir = argv[1];
    if (argc > 2 && !strcmp(argv[2], "clash")) return clash_main(argc, argv);
    state_read();
    for (int i = 0; i < nstate; i++) {
        printf("line ");
        for (const char *p = state[i]; *p; p++) putchar(*p == '\t' ? '|' : *p);
        printf("\n");
    }
    return 0;
}
